#pragma once

#include <cstdint>

namespace autovsoc {

// Common conceptual job state; external register encoding stays IP-specific.
enum class IpJobState {
    Reset,
    Idle,
    Accepted,
    Busy,
    Done,
    Error
};

// Monotonic generation counter for reset/cancel safety. Reset bumps the
// generation; workers check current() after every modeled wait before
// committing output or publishing status/IRQ.
struct IpGeneration {
    uint32_t gen = 0;

    uint32_t bump()
    {
        return ++gen;
    }

    bool current(uint32_t g) const
    {
        return g == gen;
    }
};

} // namespace autovsoc
