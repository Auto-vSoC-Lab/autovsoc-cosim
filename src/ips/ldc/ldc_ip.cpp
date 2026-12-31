#include "ips/ldc/ldc_ip.h"

#include <algorithm>
#include <cstring>
#include <vector>

namespace autovsoc {

namespace {
const TimingParams &zero_timing()
{
    static const TimingParams kZero;
    return kZero;
}
} // namespace

LdcModule::LdcModule(sc_core::sc_module_name nm, SecureMemory *m,
                     const LdcTimingParams *timing, TraceSink *trace)
    : sc_core::sc_module(nm), mem(m), timing_(timing), trace_(trace)
{
    SC_THREAD(job_worker);
}

void LdcModule::trace(TraceEvent ev, uint32_t gen, uint32_t op, uint64_t addr,
                      uint32_t bytes, uint32_t result) const
{
    if (trace_ && trace_->enabled()) {
        TraceRecord rec{ev, "ldc", gen, op, addr, bytes, result};
        trace_->emit(rec);
    }
}

LdcJobContext LdcModule::latch_context() const
{
    LdcJobContext ctx;
    ctx.src_addr = bank_.src_addr;
    ctx.dest_addr = bank_.dest_addr;
    ctx.src_w = bank_.src_w;
    ctx.src_h = bank_.src_h;
    ctx.dest_w = bank_.dest_w;
    ctx.dest_h = bank_.dest_h;
    ctx.src_stride = bank_.src_stride;
    ctx.dest_stride = bank_.dest_stride;
    ctx.format = bank_.format;
    ctx.mode = bank_.mode;
    ctx.k1 = bank_.k1;
    ctx.k2 = bank_.k2;
    ctx.generation = generation_.gen;
    return ctx;
}

void LdcModule::reset()
{
    trace(TraceEvent::ResetAssert, generation_.gen, 0);
    generation_.bump();
    pending_ = false;
    bank_.reset();
    irq_.reset();
    state_ = IpJobState::Reset;
    state_ = IpJobState::Idle;
    last_error_ = 0;
    last_job_time_ = sc_core::SC_ZERO_TIME;
    ctx_ = LdcJobContext{};
    if (on_irq_change) {
        on_irq_change();
    }
    trace(TraceEvent::ResetComplete, generation_.gen, 0);
}

uint32_t LdcModule::read_reg(uint32_t off) const
{
    switch (off) {
    case 0x30: return 0;
    case 0x38: return irq_.enable();
    case 0x3c: return irq_.status();
    case 0x40: return 0;
    default: return bank_.read(off);
    }
}

void LdcModule::write_reg(uint32_t off, uint32_t val)
{
    switch (off) {
    case 0x30:
        start_job();
        break;
    case 0x38:
        irq_.set_enable(val & 3u);
        if (on_irq_change) {
            on_irq_change();
        }
        break;
    case 0x40:
        irq_.clear_w1c(val & 3u);
        if (irq_.status() == 0 &&
            (state_ == IpJobState::Done || state_ == IpJobState::Error)) {
            state_ = IpJobState::Idle;
        }
        if (on_irq_change) {
            on_irq_change();
        }
        break;
    default:
        bank_.write(off, val);
        break;
    }
}

bool LdcModule::wait_gen(const sc_core::sc_time &d, uint32_t gen)
{
    if (d != sc_core::SC_ZERO_TIME) {
        wait(d);
    }
    return generation_.current(gen);
}

LdcModule::RunOutcome LdcModule::run_job(const LdcJobContext &ctx, bool timed,
                                         uint32_t &err)
{
    err = 0;
    const TimingParams &tp = timing_ ? *timing_ : zero_timing();
    auto fail = [&](uint32_t code) {
        err = code;
        return RunOutcome::Error;
    };

    if (!mem) {
        return fail(1);
    }
    if (ctx.format != 0 || ctx.mode > 1) {
        return fail(2);
    }
    if (ctx.src_w == 0 || ctx.src_h == 0 || ctx.dest_w == 0 ||
        ctx.dest_h == 0 || ctx.src_w > max_dim_ || ctx.src_h > max_dim_ ||
        ctx.dest_w > max_dim_ || ctx.dest_h > max_dim_) {
        return fail(3);
    }
    if (ctx.src_stride < static_cast<uint64_t>(ctx.src_w) * 3u ||
        ctx.dest_stride < static_cast<uint64_t>(ctx.dest_w) * 3u) {
        return fail(4);
    }
    if (ctx.src_stride > max_stride_ || ctx.dest_stride > max_stride_) {
        return fail(5);
    }
    const uint64_t src_bytes = static_cast<uint64_t>(ctx.src_stride) * ctx.src_h;
    const uint64_t dst_bytes =
        static_cast<uint64_t>(ctx.dest_stride) * ctx.dest_h;
    if (src_bytes > max_frame_bytes_ || dst_bytes > max_frame_bytes_) {
        return fail(6);
    }
    if (static_cast<uint64_t>(ctx.src_addr) + src_bytes > 0x100000000ULL) {
        return fail(7);
    }
    if (static_cast<uint64_t>(ctx.dest_addr) + dst_bytes > 0x100000000ULL) {
        return fail(8);
    }

    std::vector<uint8_t> src(static_cast<size_t>(src_bytes));
    std::vector<uint8_t> dst(static_cast<size_t>(dst_bytes), 0);
    DmaChannel dma(mem, dma_chunk_);

    if (timed && !wait_gen(ns_delay(tp.setup_ns), ctx.generation)) {
        return RunOutcome::Cancelled;
    }

    /* Timed profile: model DMA read latency before consuming the source and
       processing/DMA write latency before committing the destination. */
    if (timed && !wait_gen(dma_delay(src_bytes, tp), ctx.generation)) {
        return RunOutcome::Cancelled;
    }
    trace(TraceEvent::DmaReadStart, ctx.generation, 0, ctx.src_addr,
          static_cast<uint32_t>(src_bytes));
    DmaResult rr = dma.read(ctx.src_addr, src.data(), src.size());
    if (!rr.ok()) {
        trace(TraceEvent::DmaReadError, ctx.generation, 0, ctx.src_addr,
              static_cast<uint32_t>(src_bytes), 1);
        return fail(10);
    }
    trace(TraceEvent::DmaReadDone, ctx.generation, 0, ctx.src_addr,
          static_cast<uint32_t>(src_bytes));

    for (uint32_t py = 0; py < ctx.dest_h; py++) {
        for (uint32_t dx = 0; dx < ctx.dest_w; dx++) {
            double sx = 0.0;
            double sy = 0.0;
            LdcCoordinateGenerator::compute(
                dx, py, ctx.src_w, ctx.src_h, ctx.dest_w, ctx.dest_h,
                ctx.mode, ctx.k1, ctx.k2, &sx, &sy);
            LdcInterpolationEngine::sample(
                src.data(), static_cast<int>(ctx.src_w),
                static_cast<int>(ctx.src_h), static_cast<int>(ctx.src_stride),
                sx, sy,
                dst.data() + static_cast<size_t>(py) * ctx.dest_stride +
                    static_cast<size_t>(dx) * 3);
        }
    }
    if (timed &&
        !wait_gen(stage_delay(
                      static_cast<double>(ctx.dest_w) * ctx.dest_h, tp),
                  ctx.generation)) {
        return RunOutcome::Cancelled;
    }
    if (timed && !wait_gen(dma_delay(dst_bytes, tp), ctx.generation)) {
        return RunOutcome::Cancelled;
    }

    trace(TraceEvent::DmaWriteStart, ctx.generation, 0, ctx.dest_addr,
          static_cast<uint32_t>(dst_bytes));
    DmaResult wr = dma.write(ctx.dest_addr, dst.data(), dst.size());
    if (!wr.ok()) {
        trace(TraceEvent::DmaWriteError, ctx.generation, 0, ctx.dest_addr,
              static_cast<uint32_t>(dst_bytes), 1);
        return fail(12);
    }
    trace(TraceEvent::DmaWriteDone, ctx.generation, 0, ctx.dest_addr,
          static_cast<uint32_t>(dst_bytes));

    if (timed && !wait_gen(ns_delay(tp.completion_ns), ctx.generation)) {
        return RunOutcome::Cancelled;
    }
    return RunOutcome::Ok;
}

void LdcModule::publish(const LdcJobContext &ctx, bool ok, uint32_t err,
                        sc_core::sc_time t0)
{
    bank_.status = ok ? (1u << kIrqDone) : (1u << kIrqErr);
    irq_.latch(ok ? (1u << kIrqDone) : (1u << kIrqErr));
    state_ = ok ? IpJobState::Done : IpJobState::Error;
    last_error_ = err;
    last_job_time_ = sc_core::sc_time_stamp() - t0;
    trace(ok ? TraceEvent::JobDone : TraceEvent::JobError, ctx.generation,
          ctx.mode, ctx.src_addr, 0, err);
    if (on_irq_change) {
        on_irq_change();
    }
}

void LdcModule::start_job()
{
    if (state_ == IpJobState::Accepted || state_ == IpJobState::Busy) {
        trace(TraceEvent::JobRejectedBusy, generation_.gen, 0);
        return;
    }
    LdcJobContext ctx = latch_context();
    bank_.status = 0;
    state_ = IpJobState::Accepted;
    state_ = IpJobState::Busy;
    trace(TraceEvent::JobAccepted, ctx.generation, ctx.mode, ctx.src_addr);

    if (profile_ == SimProfile::Functional) {
        sc_core::sc_time t0 = sc_core::sc_time_stamp();
        uint32_t err = 0;
        RunOutcome out = run_job(ctx, false, err);
        if (out != RunOutcome::Cancelled &&
            generation_.current(ctx.generation)) {
            publish(ctx, out == RunOutcome::Ok, err, t0);
        }
    } else {
        ctx_ = ctx;
        pending_ = true;
        ev_.notify(sc_core::SC_ZERO_TIME);
    }
}

void LdcModule::job_worker()
{
    for (;;) {
        wait(ev_);
        if (!pending_) {
            continue;
        }
        pending_ = false;
        LdcJobContext ctx = ctx_;
        if (!generation_.current(ctx.generation)) {
            continue;
        }
        sc_core::sc_time t0 = sc_core::sc_time_stamp();
        uint32_t err = 0;
        RunOutcome out = run_job(ctx, true, err);
        if (out == RunOutcome::Cancelled) {
            continue;
        }
        if (!generation_.current(ctx.generation)) {
            continue;
        }
        publish(ctx, out == RunOutcome::Ok, err, t0);
    }
}

} // namespace autovsoc
