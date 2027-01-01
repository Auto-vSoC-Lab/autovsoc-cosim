/*
 * Auto-vSoC v1 QEMU <-> SystemC co-simulation bridge (secure backend)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <systemc>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <unistd.h>

#include "remote-port-tlm.h"
#include "remote-port-tlm-memory-master.h"
#include "remote-port-tlm-memory-slave.h"
#include "remote-port-tlm-wires.h"

#include "bridge_tlm.h"
#include "devices/trng_module.h"
#include "devices/secdebug_module.h"
#include "devices/bootctrl_module.h"
#include "ips/isp/isp_ip.h"
#include "ips/ldc/ldc_ip.h"
#include "ips/sip/sip_ip.h"
#include "common/dma_master_registry.h"
#include "common/trace.h"
#include "infrastructure/device_map.h"
#include "infrastructure/reset_controller.h"
#include "infrastructure/soc_config.h"
#include "infrastructure/soc_address_map.h"
#include "interconnect/dma_fabric.h"
#include "memory/dram_controller.h"
#include "memory/fabric_secure_memory.h"
#include "memory/qemu_ram_backend.h"
#include "platform/autovsoc_top.h"
#include "smmu/smmu_registers.h"
#include "smmu/system_mmu.h"

using namespace sc_core;
using namespace autovsoc;

namespace {
uint16_t master_id_for(const char *name)
{
    const DmaMasterConfig *m = find_dma_master(name);
    return m ? m->qemu_master_id : 0;
}

std::string config_dir()
{
    const char *env = std::getenv("AUTOVSOC_CONFIG_DIR");
    if (env && *env && access((std::string(env) + "/soc_address_map.json").c_str(),
                              F_OK) == 0) {
        return env;
    }
    char buf[4096];
    ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n > 0) {
        buf[n] = '\0';
        std::string exe(buf);
        size_t p1 = exe.find_last_of('/');
        if (p1 != std::string::npos) {
            std::string build = exe.substr(0, p1);
            size_t p2 = build.find_last_of('/');
            if (p2 != std::string::npos) {
                std::string c = build.substr(0, p2) + "/configs";
                if (access((c + "/soc_address_map.json").c_str(), F_OK) == 0) {
                    return c;
                }
            }
        }
    }
    return "configs";
}

// Dedicated direct guest-memory walker path (bypasses firewall/SMMU).
class GuestRamWalker : public WalkerMemory {
public:
    void set_memory(SecureMemory *mem) { mem_ = mem; }
    bool read(uint64_t address, uint8_t *buf, size_t length) override
    {
        if (!mem_ || address > 0xffffffffULL ||
            length > 0x100000000ULL - address) {
            return false;
        }
        return mem_->read(static_cast<uint32_t>(address), buf, length);
    }

private:
    SecureMemory *mem_ = nullptr;
};

struct SwitchableSmmuHook : DmaSmmuHook {
    SystemMmu *mmu = nullptr;
    const bool *active = nullptr;

    DmaError translate(const DmaRequest &request, uint64_t address,
                       size_t length, uint64_t &out_address) override
    {
        if (!active || !*active || !mmu) {
            out_address = address;
            return DmaError::Ok;
        }
        return mmu->translate(request, address, length, out_address);
    }
};

DmaAttributes fabric_attrs(uint16_t logical_master, uint16_t stream)
{
    DmaAttributes a;
    a.logical_master_id = logical_master;
    a.requester_id = logical_master;
    a.stream_id = stream;
    a.security = SecurityState::NonSecure;
    a.privilege = PrivilegeLevel::Privileged;
    return a;
}
} // namespace

struct AutoVSocCosimTop : sc_module {
    SC_HAS_PROCESS(AutoVSocCosimTop);

    SocConfig cfg_;
    TraceSink trace_;
    AutoVSocTop platform_;
    std::string sk_descr_;
    sc_signal<bool> rst;
    remoteport_tlm rp;
    remoteport_tlm_memory_slave mm_mem;
    remoteport_tlm_memory_master mm_hsm;
    remoteport_tlm_memory_master mm_trng;
    remoteport_tlm_memory_master mm_secdebug;
    remoteport_tlm_memory_master mm_bootctrl;
    remoteport_tlm_memory_master mm_isp;
    remoteport_tlm_memory_master mm_ldc;
    remoteport_tlm_memory_master mm_smmu;
    remoteport_tlm_memory_master mm_ctrl;
    remoteport_tlm_wires wires;
    RemoteMemory sysmem;
    MasterSecureMemory isp_mem;
    MasterSecureMemory ldc_mem;
    bool smmu_active_ = false;
    FabricSecureMemory isp_fabric_mem;
    FabricSecureMemory ldc_fabric_mem;
    FabricSecureMemory sip_fabric_mem;
    HsmModule hsm;
    TrngModule trng;
    SecdebugModule secdebug;
    RemoteOtp otp;
    BootctrlModule bootctrl;
    IspModule isp;
    LdcModule ldc;
    SystemMmu smmu_;
    SmmuRegisters smmu_regs_;
    GuestRamWalker walker_mem_;
    std::unique_ptr<QemuRamBackend> ram_backend_;
    std::unique_ptr<DramController> dram_target_;
    std::unique_ptr<DmaFabric> fabric_;
    SwitchableSmmuHook smmu_hook_;
    std::unique_ptr<RequesterRegTlmBridge<SmmuRegisters>> br_smmu_;
    RegTlmBridge<HsmModule> br_hsm;
    RegTlmBridge<TrngModule> br_trng;
    RegTlmBridge<SecdebugModule> br_secdebug;
    RegTlmBridge<BootctrlModule> br_bootctrl;
    RegTlmBridge<IspModule> br_isp;
    RegTlmBridge<LdcModule> br_ldc;
    CtrlBridge br_ctrl;
    ResetController reset_ctl_;
    // IRQ lines are written from MMIO access, reset and timed worker
    // completion contexts, so multiple SystemC writers are allowed.
    sc_vector<sc_signal<bool, sc_core::SC_MANY_WRITERS>> irq_lines;

    AutoVSocCosimTop(sc_module_name nm, const char *sock_path)
        : sc_module(nm),
          cfg_(SocConfig::from_env()),
          trace_(cfg_.trace_enabled),
          sk_descr_(std::string("unix:") + sock_path),
          rst("rst"),
          rp("rp", -1, sk_descr_.c_str(), nullptr, false),
          mm_mem("mm_mem"),
          mm_hsm("mm_hsm"),
          mm_trng("mm_trng"),
          mm_secdebug("mm_secdebug"),
          mm_bootctrl("mm_bootctrl"),
          mm_isp("mm_isp"),
          mm_ldc("mm_ldc"),
          mm_smmu("mm_smmu"),
          mm_ctrl("mm_ctrl"),
          wires("wires", RP_IRQ_NUM, 0, true),
          sysmem("sysmem", master_id_for("system")),
          isp_mem(&sysmem, master_id_for("isp")),
          ldc_mem(&sysmem, master_id_for("ldc")),
          isp_fabric_mem(nullptr, &isp_mem,
                         fabric_attrs(2, 0x010), &smmu_active_),
          ldc_fabric_mem(nullptr, &ldc_mem,
                         fabric_attrs(3, 0x011), &smmu_active_),
          sip_fabric_mem(nullptr, &sysmem,
                         fabric_attrs(5, 0x012), &smmu_active_),
          hsm("hsm", &sip_fabric_mem, &cfg_.sip, &trace_),
          trng("trng"),
          secdebug("secdebug"),
          otp(&sysmem),
          bootctrl("bootctrl", &sysmem, &hsm, &secdebug, &otp),
          isp("isp", &isp_fabric_mem, &cfg_.isp, &trace_),
          ldc("ldc", &ldc_fabric_mem, &cfg_.ldc, &trace_),
          smmu_regs_(&smmu_),
          br_hsm("br_hsm", &hsm, device_mmio_base(RP_DEV_HSM),
                 device_mmio_size(RP_DEV_HSM),
                 [this]() { update_irqs(); }, &cfg_.sip),
          br_trng("br_trng", &trng, device_mmio_base(RP_DEV_TRNG),
                  device_mmio_size(RP_DEV_TRNG),
                  [this]() { update_irqs(); }, &cfg_.soc),
          br_secdebug("br_secdebug", &secdebug,
                      device_mmio_base(RP_DEV_SECDEBUG),
                      device_mmio_size(RP_DEV_SECDEBUG),
                      [this]() { update_irqs(); }, &cfg_.soc),
          br_bootctrl("br_bootctrl", &bootctrl,
                      device_mmio_base(RP_DEV_BOOTCTRL),
                      device_mmio_size(RP_DEV_BOOTCTRL),
                      [this]() { update_irqs(); }, &cfg_.soc),
          br_isp("br_isp", &isp, device_mmio_base(RP_DEV_ISP),
                 device_mmio_size(RP_DEV_ISP),
                 [this]() { update_irqs(); }, &cfg_.isp),
          br_ldc("br_ldc", &ldc, device_mmio_base(RP_DEV_LDC),
                 device_mmio_size(RP_DEV_LDC),
                 [this]() { update_irqs(); }, &cfg_.ldc),
          br_ctrl("br_ctrl",
                  [this](uint32_t id) { reset_ctl_.reset_module(id); }),
          irq_lines("irq_lines", RP_IRQ_NUM)
    {
        std::string cfgdir = config_dir();
        std::string err;
        if (!platform_.initialize(cfgdir + "/compact.json",
                                  cfgdir + "/soc_address_map.json",
                                  cfgdir + "/ip_manifest.json", &err)) {
            std::fprintf(stderr, "cosim: platform init failed: %s\n",
                         err.c_str());
            std::exit(1);
        }
        const AddressRegion *dram = platform_.address_map.find_by_id("dram");
        uint64_t dram_base = dram ? dram->base : 0x80000000ULL;
        uint64_t dram_size = dram ? dram->size : cfg_.dram_bytes;
        platform_.memory_service.set_trace(&trace_);
        ram_backend_ = std::make_unique<QemuRamBackend>(
            &sysmem, dram_base, dram_size, cfg_.dma_chunk);
        dram_target_ = std::make_unique<DramController>(
            ram_backend_.get(), dram_base, dram_size, DramTimingConfig{});
        if (!platform_.memory_service.attach_target(
                "dram", dram_target_.get(), &err)) {
            std::fprintf(stderr, "cosim: DRAM target attach failed: %s\n",
                         err.c_str());
            std::exit(1);
        }
        DmaFabricConfig fc;
        fc.max_burst_bytes = cfg_.fabric_max_burst_bytes;
        fc.per_master_outstanding = cfg_.fabric_max_outstanding;
        fc.per_target_outstanding = cfg_.fabric_max_outstanding;
        fc.total_queue = cfg_.fabric_queue_depth;
        fabric_ = std::make_unique<DmaFabric>(
            platform_.address_map, platform_.memory_service, fc);
        walker_mem_.set_memory(&sysmem);
        smmu_.set_walker_memory(&walker_mem_);
        smmu_hook_.mmu = &smmu_;
        smmu_hook_.active = &smmu_active_;
        fabric_->set_smmu_hook(&smmu_hook_);
        isp_fabric_mem.set_fabric(fabric_.get());
        ldc_fabric_mem.set_fabric(fabric_.get());
        sip_fabric_mem.set_fabric(fabric_.get());

        rp.rst(rst);
        rp.register_dev(RP_DEV_MEM, &mm_mem);
        rp.register_dev(RP_DEV_HSM, &mm_hsm);
        rp.register_dev(RP_DEV_TRNG, &mm_trng);
        rp.register_dev(RP_DEV_SECDEBUG, &mm_secdebug);
        rp.register_dev(RP_DEV_BOOTCTRL, &mm_bootctrl);
        rp.register_dev(RP_DEV_ISP, &mm_isp);
        rp.register_dev(RP_DEV_LDC, &mm_ldc);
        rp.register_dev(RP_DEV_SMMU, &mm_smmu);
        rp.register_dev(RP_DEV_CTRL, &mm_ctrl);
        rp.register_dev(RP_WIRES_DEV, &wires);

        const AddressRegion *smmu_region =
            platform_.address_map.find_by_id("smmu_sc");
        uint64_t smmu_base = smmu_region ? smmu_region->base : 0x22300000ULL;
        uint64_t smmu_size = smmu_region ? smmu_region->size : 0x1000ULL;
        br_smmu_ = std::make_unique<RequesterRegTlmBridge<SmmuRegisters>>(
            "br_smmu", &smmu_regs_, smmu_base, smmu_size,
            [this]() { smmu_active_ = smmu_regs_.configured(); });

        mm_hsm.sk.bind(br_hsm.sk);
        mm_trng.sk.bind(br_trng.sk);
        mm_secdebug.sk.bind(br_secdebug.sk);
        mm_bootctrl.sk.bind(br_bootctrl.sk);
        mm_isp.sk.bind(br_isp.sk);
        mm_ldc.sk.bind(br_ldc.sk);
        mm_smmu.sk.bind(br_smmu_->sk);
        mm_ctrl.sk.bind(br_ctrl.sk);
        sysmem.init_sock.bind(mm_mem.sk);

        for (unsigned int i = 0; i < RP_IRQ_NUM; i++) {
            wires.wires_in[i](irq_lines[i]);
        }

        /* Simulation profile and model resource limits from SocConfig. */
        isp.set_profile(cfg_.profile);
        isp.set_limits(cfg_.isp_max_dim, cfg_.isp_max_stride,
                       cfg_.isp_max_frame_bytes, cfg_.isp_max_pixels);
        isp.set_dma_chunk(cfg_.dma_chunk);
        ldc.set_profile(cfg_.profile);
        ldc.set_limits(cfg_.ldc_max_dim, cfg_.ldc_max_stride,
                       cfg_.ldc_max_frame_bytes);
        ldc.set_dma_chunk(cfg_.dma_chunk);
        hsm.set_profile(cfg_.profile);
        hsm.set_max_buf(cfg_.sip_max_buf);
        hsm.set_dma_chunk(cfg_.dma_chunk);

        /* Initial reset before IRQ callbacks are attached (elaboration-time
           reset must not write SystemC signals). */
        hsm.reset();
        trng.reset();
        secdebug.reset();
        bootctrl.reset();
        isp.reset();
        ldc.reset();

        /* Event-driven IRQ wire refresh on completion/error/W1C/reset. */
        hsm.on_irq_change = [this]() { update_irqs(); };
        isp.on_irq_change = [this]() { update_irqs(); };
        ldc.on_irq_change = [this]() { update_irqs(); };

        /* Reset distribution via ResetController (RP_DEV_CTRL device ids). */
        reset_ctl_.set_on_reset([this](uint32_t) { update_irqs(); });
        reset_ctl_.register_device(RP_DEV_HSM, [this]() { hsm.reset(); });
        reset_ctl_.register_device(RP_DEV_TRNG, [this]() { trng.reset(); });
        reset_ctl_.register_device(RP_DEV_SECDEBUG,
                                   [this]() { secdebug.reset(); });
        reset_ctl_.register_device(RP_DEV_BOOTCTRL,
                                   [this]() { bootctrl.reset(); });
        reset_ctl_.register_device(RP_DEV_ISP, [this]() { isp.reset(); });
        reset_ctl_.register_device(RP_DEV_LDC, [this]() { ldc.reset(); });
        reset_ctl_.register_device(RP_DEV_SMMU, [this]() {
            smmu_regs_.reset();
            smmu_active_ = false;
        });

        SC_THREAD(reset_thread);
    }

    void update_irqs()
    {
        irq_lines[RP_IRQ_HSM_DONE].write(hsm.irq_done());
        irq_lines[RP_IRQ_HSM_ERR].write(hsm.irq_err());
        irq_lines[RP_IRQ_HSM_ALERT].write(hsm.irq_alert());
        irq_lines[RP_IRQ_TRNG].write((trng.read_reg(0x08) & 1u) != 0);
        irq_lines[RP_IRQ_SECDEBUG].write(secdebug.state() >= 2);
        irq_lines[RP_IRQ_BOOTCTRL].write(bootctrl.irq());
        irq_lines[RP_IRQ_ISP].write(isp.irq());
        irq_lines[RP_IRQ_LDC].write(ldc.irq());
    }

    void reset_module(uint32_t id)
    {
        reset_ctl_.reset_module(id);
    }

    void reset_thread()
    {
        update_irqs();
        rst.write(true);
        wait(10, SC_NS);
        rst.write(false);
    }
};

int sc_main(int argc, char **argv)
{
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s <unix-socket-path>\n", argv[0]);
        return 2;
    }
    AutoVSocCosimTop top("top", argv[1]);
    sc_start();
    return 0;
}
