#pragma once

#include <systemc>
#include <cstdint>
#include <functional>

#include "common/secure_mem.h"
#include "common/ip_state.h"
#include "common/ip_timing.h"
#include "common/irq_controller.h"
#include "common/dma_channel.h"
#include "common/trace.h"
#include "ips/sip/sip_registers.h"
#include "ips/sip/sip_scheduler.h"
#include "ips/sip/key_vault.h"
#include "ips/sip/engines/sha_hardware_engine.h"
#include "ips/sip/engines/aes_hardware_engine.h"
#include "ips/sip/engines/hmac_hardware_engine.h"
#include "ips/sip/engines/ecdsa_hardware_engine.h"

namespace autovsoc {

using SipTimingParams = TimingParams;

#define AUTOVSOC_SEC_HSM_CMD_SHA256            1
#define AUTOVSOC_SEC_HSM_CMD_HMAC_SHA256       2
#define AUTOVSOC_SEC_HSM_CMD_AES_CTR_ENC       3
#define AUTOVSOC_SEC_HSM_CMD_AES_CTR_DEC       4
#define AUTOVSOC_SEC_HSM_CMD_AES_CMAC          5
#define AUTOVSOC_SEC_HSM_CMD_ECDSA_P256_VERIFY 6
#define AUTOVSOC_SEC_HSM_CMD_LOAD_KEY          7

#define AUTOVSOC_SEC_RES_OK        0
#define AUTOVSOC_SEC_RES_BAD_CMD   1
#define AUTOVSOC_SEC_RES_BAD_SLOT  2
#define AUTOVSOC_SEC_RES_BAD_LEN   3
#define AUTOVSOC_SEC_RES_CRYPTO    4
#define AUTOVSOC_SEC_RES_VERIFY    5
#define AUTOVSOC_SEC_RES_UNSUPP    6

#define AUTOVSOC_SEC_CAP_SHA256      (1u << 0)
#define AUTOVSOC_SEC_CAP_HMAC        (1u << 1)
#define AUTOVSOC_SEC_CAP_AES128_CTR  (1u << 2)
#define AUTOVSOC_SEC_CAP_AES256_CTR  (1u << 3)
#define AUTOVSOC_SEC_CAP_AES_CMAC    (1u << 4)
#define AUTOVSOC_SEC_CAP_ECDSA_P256  (1u << 5)

// External QEMU-facing HSM device (device ID 1). Internally the SIP
// Security IP: register bank, command scheduler, engines, DMA, IRQ/timing.
class HsmModule : public sc_core::sc_module {
public:
    static constexpr uint32_t kMaxBuf = 4096;
    static constexpr uint32_t kHardMaxBuf = 65536;

    SecureMemory *mem;
    std::function<void()> on_irq_change;

    SC_HAS_PROCESS(HsmModule);

    HsmModule(sc_core::sc_module_name nm, SecureMemory *m,
              const SipTimingParams *timing = nullptr,
              TraceSink *trace = nullptr);

    void reset();
    uint32_t read_reg(uint32_t off);
    void write_reg(uint32_t off, uint32_t val);
    uint32_t capability() const;
    uint32_t irq_status() const
    {
        return irq_.status();
    }
    uint32_t irq_enable() const
    {
        return irq_.enable();
    }
    uint32_t security_event() const
    {
        return security_event_;
    }
    bool irq_done() const
    {
        return (irq_.status() & 1u) && (irq_.enable() & 1u);
    }
    bool irq_err() const
    {
        return (irq_.status() & 2u) && (irq_.enable() & 2u);
    }
    bool irq_alert() const
    {
        return (irq_.status() & 4u) && (irq_.enable() & 4u);
    }
    bool irq() const
    {
        return irq_.irq();
    }
    bool hmac_boot(unsigned slot, const uint8_t *msg, size_t len,
                   uint8_t out[32]) const;
    void run_command(uint32_t cmd);

    IpJobState state() const
    {
        return sched_.state();
    }
    uint32_t last_error() const
    {
        return last_error_;
    }
    sc_core::sc_time last_job_time() const
    {
        return last_job_time_;
    }

    void set_profile(SimProfile p)
    {
        profile_ = p;
    }
    void set_max_buf(uint32_t max_buf)
    {
        if (max_buf == 0) {
            max_buf_ = kMaxBuf;
        } else if (max_buf > kHardMaxBuf) {
            max_buf_ = kHardMaxBuf;
        } else {
            max_buf_ = max_buf;
        }
    }
    void set_dma_chunk(uint32_t chunk)
    {
        dma_chunk_ = chunk ? chunk : 4096;
    }
    void set_timing(const SipTimingParams *t)
    {
        timing_ = t;
    }
    void set_trace(TraceSink *t)
    {
        trace_ = t;
    }

private:
    struct ExecResult {
        uint32_t rc;
        bool cancelled;
    };

    void command_worker();
    void start_command(uint32_t cmd);
    ExecResult execute(const SipJobContext &ctx, bool timed);
    void publish(const SipJobContext &ctx, uint32_t rc, sc_core::sc_time t0);
    bool wait_current(const sc_core::sc_time &d, uint32_t gen);
    void trace(TraceEvent ev, uint32_t gen, uint32_t op, uint64_t addr = 0,
               uint32_t bytes = 0, uint32_t result = 0) const;

    SipRegisterBank bank_;
    IrqController irq_;
    uint32_t security_event_ = 0;
    SipCommandScheduler sched_;
    KeyVault kv_;
    ShaHardwareEngine sha_;
    AesHardwareEngine aes_;
    HmacHardwareEngine hmac_;
    EcdsaHardwareEngine ecdsa_;
    SimProfile profile_ = SimProfile::Functional;
    uint32_t max_buf_ = kMaxBuf;
    uint32_t dma_chunk_ = 4096;
    uint32_t last_error_ = 0;
    sc_core::sc_time last_job_time_;
    const SipTimingParams *timing_;
    TraceSink *trace_;
    sc_core::sc_event ev_;
};

using SipModule = HsmModule;

} // namespace autovsoc
