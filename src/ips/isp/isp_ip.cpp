#include "ips/isp/isp_ip.h"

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

IspModule::IspModule(sc_core::sc_module_name nm, SecureMemory *m,
                     const IspTimingParams *timing, TraceSink *trace)
    : sc_core::sc_module(nm), mem(m), timing_(timing), trace_(trace)
{
    SC_THREAD(job_worker);
}

void IspModule::trace(TraceEvent ev, uint32_t gen, uint32_t op, uint64_t addr,
                      uint32_t bytes, uint32_t result) const
{
    if (trace_ && trace_->enabled()) {
        TraceRecord rec{ev, "isp", gen, op, addr, bytes, result};
        trace_->emit(rec);
    }
}

IspJobContext IspModule::latch_context() const
{
    IspJobContext ctx;
    ctx.src_addr = bank_.src_addr;
    ctx.dest_addr = bank_.dest_addr;
    ctx.w = bank_.src_w;
    ctx.h = bank_.src_h;
    ctx.src_stride = bank_.src_stride;
    ctx.dest_stride = bank_.dest_stride;
    ctx.src_format = bank_.src_format;
    ctx.dest_format = bank_.dest_format;
    ctx.config = bank_.config;
    ctx.generation = generation_.gen;
    return ctx;
}

void IspModule::reset()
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
    ctx_ = IspJobContext{};
    if (on_irq_change) {
        on_irq_change();
    }
    trace(TraceEvent::ResetComplete, generation_.gen, 0);
}

uint32_t IspModule::read_reg(uint32_t off) const
{
    switch (off) {
    case 0x24: return 0;
    case 0x2c: return irq_.enable();
    case 0x30: return irq_.status();
    case 0x34: return 0;
    default: return bank_.read(off);
    }
}

void IspModule::write_reg(uint32_t off, uint32_t val)
{
    switch (off) {
    case 0x24:
        start_job();
        break;
    case 0x2c:
        irq_.set_enable(val & 3u);
        if (on_irq_change) {
            on_irq_change();
        }
        break;
    case 0x34:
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

bool IspModule::wait_gen(const sc_core::sc_time &d, uint32_t gen)
{
    if (d != sc_core::SC_ZERO_TIME) {
        wait(d);
    }
    return generation_.current(gen);
}

IspModule::RunOutcome IspModule::run_job(const IspJobContext &ctx, bool timed,
                                         uint32_t &err)
{
    err = 0;
    const TimingParams &tp = timing_ ? *timing_ : zero_timing();
    const uint32_t w = ctx.w;
    const uint32_t h = ctx.h;
    const uint32_t bpp_in = ctx.src_format ? 4u : 3u;
    const uint32_t bpp_out = ctx.dest_format ? 4u : 3u;

    auto fail = [&](uint32_t code) {
        err = code;
        return RunOutcome::Error;
    };

    // Validate before any allocation.
    if (!mem || ctx.config == 0) {
        return fail(1);
    }
    if (ctx.src_format > 1 || ctx.dest_format > 1) {
        return fail(2);
    }
    if (!(ctx.src_format == ctx.dest_format ||
          (ctx.src_format == 0 && ctx.dest_format == 1))) {
        return fail(3);
    }
    if (w == 0 || h == 0 || w > max_dim_ || h > max_dim_) {
        return fail(4);
    }
    const uint64_t src_row_bytes = static_cast<uint64_t>(w) * bpp_in;
    const uint64_t dst_row_bytes = static_cast<uint64_t>(w) * bpp_out;
    if (ctx.src_stride < src_row_bytes || ctx.dest_stride < dst_row_bytes) {
        return fail(5);
    }
    if (ctx.src_stride > max_stride_ || ctx.dest_stride > max_stride_) {
        return fail(6);
    }
    const uint64_t pixels = static_cast<uint64_t>(w) * h;
    const uint64_t src_frame_bytes =
        static_cast<uint64_t>(ctx.src_stride) * h;
    const uint64_t dst_frame_bytes =
        static_cast<uint64_t>(ctx.dest_stride) * h;
    if (pixels > max_pixels_ || src_frame_bytes > max_frame_bytes_ ||
        dst_frame_bytes > max_frame_bytes_) {
        return fail(6);
    }
    if (static_cast<uint64_t>(ctx.src_addr) + src_frame_bytes >
        0x100000000ULL) {
        return fail(7);
    }
    if (static_cast<uint64_t>(ctx.dest_addr) + dst_frame_bytes >
        0x100000000ULL) {
        return fail(8);
    }

    IspProcessingPipeline pipeline(ctx.src_format, ctx.dest_format);
    if (!pipeline.valid()) {
        return fail(3);
    }

    std::vector<uint8_t> in_row(static_cast<size_t>(w) * bpp_in);
    std::vector<uint8_t> out_row(ctx.dest_stride);
    DmaChannel dma(mem, dma_chunk_);
    IspStageConfig stage_cfg{ctx.src_format, ctx.dest_format};

    if (timed && !wait_gen(ns_delay(tp.setup_ns), ctx.generation)) {
        return RunOutcome::Cancelled;
    }

    for (uint32_t y = 0; y < h; y++) {
        /* Timed profile: model the DMA read stage before consuming the row. */
        if (timed &&
            !wait_gen(dma_delay(in_row.size(), tp), ctx.generation)) {
            return RunOutcome::Cancelled;
        }
        const uint32_t src_addr = ctx.src_addr + y * ctx.src_stride;
        trace(TraceEvent::DmaReadStart, ctx.generation, 0, src_addr,
              static_cast<uint32_t>(in_row.size()));
        DmaResult rr = dma.read(src_addr, in_row.data(), in_row.size());
        if (!rr.ok()) {
            trace(TraceEvent::DmaReadError, ctx.generation, 0, src_addr,
                  static_cast<uint32_t>(in_row.size()), 1);
            return fail(10);
        }
        trace(TraceEvent::DmaReadDone, ctx.generation, 0, src_addr,
              static_cast<uint32_t>(in_row.size()));

        std::fill(out_row.begin(), out_row.end(), 0);
        IspRowView in{in_row.data(), w, ctx.src_stride, ctx.src_format};
        IspRowView out{out_row.data(), w, ctx.dest_stride, ctx.dest_format};
        StageResult sr = pipeline.run(in, out, stage_cfg);
        if (!sr.ok) {
            return fail(sr.error ? sr.error : 11);
        }
        /* Timed profile: model processing and DMA write latency before
           committing the row to guest memory. */
        if (timed &&
            !wait_gen(stage_delay(static_cast<double>(w), tp),
                      ctx.generation)) {
            return RunOutcome::Cancelled;
        }
        if (timed &&
            !wait_gen(dma_delay(out_row.size(), tp), ctx.generation)) {
            return RunOutcome::Cancelled;
        }

        const uint32_t dest_addr = ctx.dest_addr + y * ctx.dest_stride;
        trace(TraceEvent::DmaWriteStart, ctx.generation, 0, dest_addr,
              static_cast<uint32_t>(out_row.size()));
        DmaResult wr =
            dma.write(dest_addr, out_row.data(), out_row.size());
        if (!wr.ok()) {
            trace(TraceEvent::DmaWriteError, ctx.generation, 0, dest_addr,
                  static_cast<uint32_t>(out_row.size()), 1);
            return fail(12);
        }
        trace(TraceEvent::DmaWriteDone, ctx.generation, 0, dest_addr,
              static_cast<uint32_t>(out_row.size()));
    }

    if (timed && !wait_gen(ns_delay(tp.completion_ns), ctx.generation)) {
        return RunOutcome::Cancelled;
    }
    return RunOutcome::Ok;
}

void IspModule::publish(const IspJobContext &ctx, bool ok, uint32_t err,
                        sc_core::sc_time t0)
{
    bank_.status = ok ? (1u << kIrqDone) : (1u << kIrqErr);
    irq_.latch(ok ? (1u << kIrqDone) : (1u << kIrqErr));
    state_ = ok ? IpJobState::Done : IpJobState::Error;
    last_error_ = err;
    last_job_time_ = sc_core::sc_time_stamp() - t0;
    trace(ok ? TraceEvent::JobDone : TraceEvent::JobError, ctx.generation,
          ctx.config, ctx.src_addr, 0, err);
    if (on_irq_change) {
        on_irq_change();
    }
}

void IspModule::start_job()
{
    if (state_ == IpJobState::Accepted || state_ == IpJobState::Busy) {
        trace(TraceEvent::JobRejectedBusy, generation_.gen, 0);
        return;
    }
    IspJobContext ctx = latch_context();
    bank_.status = 0;
    state_ = IpJobState::Accepted;
    state_ = IpJobState::Busy;
    trace(TraceEvent::JobAccepted, ctx.generation, ctx.config, ctx.src_addr);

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

void IspModule::job_worker()
{
    for (;;) {
        wait(ev_);
        if (!pending_) {
            continue;
        }
        pending_ = false;
        IspJobContext ctx = ctx_;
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
