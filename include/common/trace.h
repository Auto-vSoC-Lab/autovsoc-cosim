#pragma once

#include <cstdint>

namespace autovsoc {

enum class TraceEvent {
    MmioRead,
    MmioWrite,
    JobAccepted,
    JobRejectedBusy,
    DmaReadStart,
    DmaReadDone,
    DmaReadError,
    DmaWriteStart,
    DmaWriteDone,
    DmaWriteError,
    StageStart,
    StageDone,
    JobDone,
    JobError,
    IrqAssert,
    IrqDeassert,
    ResetAssert,
    ResetComplete,
    MemRead,
    MemWrite
};

struct TraceRecord {
    TraceEvent event;
    const char *ip;
    uint32_t generation;
    uint32_t op;
    uint64_t addr;
    uint32_t bytes;
    uint32_t result;
};

const char *trace_event_name(TraceEvent event);

// Lightweight stderr trace sink. Disabled by default; never logs key bytes,
// plaintext, or payload dumps.
class TraceSink {
public:
    explicit TraceSink(bool enabled = false) : enabled_(enabled)
    {
    }

    bool enabled() const
    {
        return enabled_;
    }

    void set_enabled(bool enabled)
    {
        enabled_ = enabled;
    }

    void emit(const TraceRecord &record) const;

private:
    bool enabled_;
};

} // namespace autovsoc
