/*
 * Auto-vSoC v1 QEMU <-> SystemC co-simulation bridge (secure backend)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <systemc>
#include <cstdio>
#include <string>

#include "remote-port-tlm.h"
#include "remote-port-tlm-memory-master.h"
#include "remote-port-tlm-memory-slave.h"
#include "remote-port-tlm-wires.h"

#include "bridge_tlm.h"
#include "hsm_module.h"
#include "trng_module.h"
#include "secdebug_module.h"
#include "bootctrl_module.h"
#include "isp_module.h"
#include "ldc_module.h"

using namespace sc_core;

struct AutoVSocCosimTop : sc_module {
    SC_HAS_PROCESS(AutoVSocCosimTop);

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
    remoteport_tlm_memory_master mm_ctrl;
    remoteport_tlm_wires wires;
    RemoteMemory sysmem;
    MasterSecureMemory isp_mem;
    MasterSecureMemory ldc_mem;
    autovsoc::HsmModule hsm;
    autovsoc::TrngModule trng;
    autovsoc::SecdebugModule secdebug;
    RemoteOtp otp;
    autovsoc::BootctrlModule bootctrl;
    autovsoc::IspModule isp;
    autovsoc::LdcModule ldc;
    RegTlmBridge<autovsoc::HsmModule> br_hsm;
    RegTlmBridge<autovsoc::TrngModule> br_trng;
    RegTlmBridge<autovsoc::SecdebugModule> br_secdebug;
    RegTlmBridge<autovsoc::BootctrlModule> br_bootctrl;
    RegTlmBridge<autovsoc::IspModule> br_isp;
    RegTlmBridge<autovsoc::LdcModule> br_ldc;
    CtrlBridge br_ctrl;
    sc_vector<sc_signal<bool>> irq_lines;

    AutoVSocCosimTop(sc_module_name nm, const char *sock_path)
        : sc_module(nm),
          sk_descr_(std::string("unix:") + sock_path),
          rst("rst"),
          rp("rp", -1, sk_descr_.c_str(), nullptr, true),
          mm_mem("mm_mem"),
          mm_hsm("mm_hsm"),
          mm_trng("mm_trng"),
          mm_secdebug("mm_secdebug"),
          mm_bootctrl("mm_bootctrl"),
          mm_isp("mm_isp"),
          mm_ldc("mm_ldc"),
          mm_ctrl("mm_ctrl"),
          wires("wires", RP_IRQ_NUM, 0, true),
          sysmem("sysmem", 0),
          isp_mem(&sysmem, 2),
          ldc_mem(&sysmem, 3),
          hsm("hsm", &sysmem),
          trng("trng"),
          secdebug("secdebug"),
          otp(&sysmem),
          bootctrl("bootctrl", &sysmem, &hsm, &secdebug, &otp),
          isp("isp", &isp_mem),
          ldc("ldc", &ldc_mem),
          br_hsm("br_hsm", &hsm, 0x24000000ULL, 0x1000,
                 [this]() { update_irqs(); }),
          br_trng("br_trng", &trng, 0x24200000ULL, 0x1000,
                  [this]() { update_irqs(); }),
          br_secdebug("br_secdebug", &secdebug, 0x24300000ULL, 0x1000,
                      [this]() { update_irqs(); }),
          br_bootctrl("br_bootctrl", &bootctrl, 0x10008000ULL, 0x1000,
                      [this]() { update_irqs(); }),
          br_isp("br_isp", &isp, 0x22100000ULL, 0x1000,
                 [this]() { update_irqs(); }),
          br_ldc("br_ldc", &ldc, 0x22200000ULL, 0x1000,
                 [this]() { update_irqs(); }),
          br_ctrl("br_ctrl", [this](uint32_t id) { reset_module(id); }),
          irq_lines("irq_lines", RP_IRQ_NUM)
    {
        rp.rst(rst);
        rp.register_dev(RP_DEV_MEM, &mm_mem);
        rp.register_dev(RP_DEV_HSM, &mm_hsm);
        rp.register_dev(RP_DEV_TRNG, &mm_trng);
        rp.register_dev(RP_DEV_SECDEBUG, &mm_secdebug);
        rp.register_dev(RP_DEV_BOOTCTRL, &mm_bootctrl);
        rp.register_dev(RP_DEV_ISP, &mm_isp);
        rp.register_dev(RP_DEV_LDC, &mm_ldc);
        rp.register_dev(RP_DEV_CTRL, &mm_ctrl);
        rp.register_dev(RP_WIRES_DEV, &wires);

        mm_hsm.sk.bind(br_hsm.sk);
        mm_trng.sk.bind(br_trng.sk);
        mm_secdebug.sk.bind(br_secdebug.sk);
        mm_bootctrl.sk.bind(br_bootctrl.sk);
        mm_isp.sk.bind(br_isp.sk);
        mm_ldc.sk.bind(br_ldc.sk);
        mm_ctrl.sk.bind(br_ctrl.sk);
        sysmem.init_sock.bind(mm_mem.sk);

        for (unsigned int i = 0; i < RP_IRQ_NUM; i++) {
            wires.wires_in[i](irq_lines[i]);
        }
        hsm.reset();
        trng.reset();
        secdebug.reset();
        bootctrl.reset();
        isp.reset();
        ldc.reset();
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
        switch (id) {
        case RP_DEV_HSM: hsm.reset(); break;
        case RP_DEV_TRNG: trng.reset(); break;
        case RP_DEV_SECDEBUG: secdebug.reset(); break;
        case RP_DEV_BOOTCTRL: bootctrl.reset(); break;
        case RP_DEV_ISP: isp.reset(); break;
        case RP_DEV_LDC: ldc.reset(); break;
        default: return;
        }
        update_irqs();
    }

    void reset_thread()
    {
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
