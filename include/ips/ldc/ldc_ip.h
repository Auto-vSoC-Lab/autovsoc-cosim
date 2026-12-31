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
#include "ips/ldc/ldc_registers.h"
#include "ips/ldc/ldc_coordinate.h"
#include "ips/ldc/ldc_interpolation.h"

namespace autovsoc {

using LdcTimingParams = TimingParams;

struct LdcJobContext {
    uint32_t src_addr = 0;
    uint32_t dest_addr = 0;
    uint32_t src_w = 0;
    uint32_t src_h = 0;
    uint32_t dest_w = 0;
    uint32_t dest_h = 0;
    uint32_t src_stride = 0;
    uint32_t dest_stride = 0;
    uint32_t format = 0;
    uint32_t mode = 0;
    int32_t k1 = 0;
    int32_t k2 = 0;
    uint32_t generation = 0;
};

class LdcModule : public sc_core::sc_module {
public:
    static constexpr uint32_t kMaxDim = 256;
    static constexpr uint32_t kIrqDone = 0;
    static constexpr uint32_t kIrqErr = 1;

    SecureMemory *mem;
    std::function<void()> on_irq_change;

    SC_HAS_PROCESS(LdcModule);

    LdcModule(sc_core::sc_module_name nm, SecureMemory *m,
              const LdcTimingParams *timing = nullptr,
              TraceSink *trace = nullptr);

    void reset();
    uint32_t read_reg(uint32_t off) const;
    void write_reg(uint32_t off, uint32_t val);
    bool irq() const
    {
        return irq_.irq();
    }
    IpJobState state() const
    {
        return state_;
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
    void set_limits(uint32_t max_dim, uint32_t max_stride,
                    uint64_t max_frame_bytes)
    {
        max_dim_ = max_dim ? max_dim : kMaxDim;
        max_stride_ = max_stride ? max_stride : 1024;
        max_frame_bytes_ = max_frame_bytes ? max_frame_bytes : (1u << 20);
    }
    void set_dma_chunk(uint32_t chunk)
    {
        dma_chunk_ = chunk ? chunk : 4096;
    }
    void set_timing(const LdcTimingParams *t)
    {
        timing_ = t;
    }
    void set_trace(TraceSink *t)
    {
        trace_ = t;
    }

private:
    enum class RunOutcome { Ok, Error, Cancelled };

    void job_worker();
    void start_job();
    LdcJobContext latch_context() const;
    RunOutcome run_job(const LdcJobContext &ctx, bool timed, uint32_t &err);
    void publish(const LdcJobContext &ctx, bool ok, uint32_t err,
                 sc_core::sc_time t0);
    bool wait_gen(const sc_core::sc_time &d, uint32_t gen);
    void trace(TraceEvent ev, uint32_t gen, uint32_t op, uint64_t addr = 0,
               uint32_t bytes = 0, uint32_t result = 0) const;

    LdcRegisterBank bank_;
    IrqController irq_;
    IpGeneration generation_;
    IpJobState state_ = IpJobState::Reset;
    SimProfile profile_ = SimProfile::Functional;
    uint32_t max_dim_ = kMaxDim;
    uint32_t max_stride_ = 1024;
    uint64_t max_frame_bytes_ = 1u << 20;
    uint32_t dma_chunk_ = 4096;
    uint32_t last_error_ = 0;
    sc_core::sc_time last_job_time_;
    const LdcTimingParams *timing_;
    TraceSink *trace_;
    sc_core::sc_event ev_;
    bool pending_ = false;
    LdcJobContext ctx_;
};

} // namespace autovsoc
