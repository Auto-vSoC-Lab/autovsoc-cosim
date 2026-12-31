#include "common/trace.h"

#include <systemc>
#include <cstdio>

namespace autovsoc {

const char *trace_event_name(TraceEvent event)
{
    switch (event) {
    case TraceEvent::MmioRead: return "MMIO_READ";
    case TraceEvent::MmioWrite: return "MMIO_WRITE";
    case TraceEvent::JobAccepted: return "JOB_ACCEPTED";
    case TraceEvent::JobRejectedBusy: return "JOB_REJECTED_BUSY";
    case TraceEvent::DmaReadStart: return "DMA_READ_START";
    case TraceEvent::DmaReadDone: return "DMA_READ_DONE";
    case TraceEvent::DmaReadError: return "DMA_READ_ERROR";
    case TraceEvent::DmaWriteStart: return "DMA_WRITE_START";
    case TraceEvent::DmaWriteDone: return "DMA_WRITE_DONE";
    case TraceEvent::DmaWriteError: return "DMA_WRITE_ERROR";
    case TraceEvent::StageStart: return "STAGE_START";
    case TraceEvent::StageDone: return "STAGE_DONE";
    case TraceEvent::JobDone: return "JOB_DONE";
    case TraceEvent::JobError: return "JOB_ERROR";
    case TraceEvent::IrqAssert: return "IRQ_ASSERT";
    case TraceEvent::IrqDeassert: return "IRQ_DEASSERT";
    case TraceEvent::ResetAssert: return "RESET_ASSERT";
    case TraceEvent::ResetComplete: return "RESET_COMPLETE";
    case TraceEvent::MemRead: return "MEM_READ";
    case TraceEvent::MemWrite: return "MEM_WRITE";
    }
    return "UNKNOWN";
}

void TraceSink::emit(const TraceRecord &record) const
{
    if (!enabled_) {
        return;
    }
    const double time_ns =
        sc_core::sc_time_stamp().to_seconds() * 1e9;
    std::fprintf(stderr,
                 "time_ns=%.0f event=%s ip=%s gen=%u op=%u addr=0x%llx "
                 "len=%u result=%u\n",
                 time_ns, trace_event_name(record.event),
                 record.ip ? record.ip : "?", record.generation, record.op,
                 static_cast<unsigned long long>(record.addr), record.bytes,
                 record.result);
}

} // namespace autovsoc
