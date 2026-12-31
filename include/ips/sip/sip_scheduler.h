#pragma once

#include <cstdint>

#include "common/ip_state.h"

namespace autovsoc {

struct SipJobContext {
    uint32_t cmd = 0;
    uint32_t src_addr = 0;
    uint32_t dest_addr = 0;
    uint32_t length = 0;
    uint32_t key_slot = 0;
    uint32_t algorithm = 0;
    uint32_t generation = 0;
};

// One in-flight command scheduler with monotonic generation for reset safety.
class SipCommandScheduler {
public:
    bool busy() const;
    // Accept a command if idle. Fills ctx.generation with the current
    // generation and latches the context; returns false if Busy.
    bool accept(SipJobContext &ctx);
    bool take_pending(SipJobContext &out);
    void complete(IpJobState final_state);
    void to_idle();
    void reset(); // bumps generation, clears pending, state Idle

    IpJobState state() const
    {
        return state_;
    }
    uint32_t generation() const
    {
        return gen_.gen;
    }
    bool current(uint32_t g) const
    {
        return gen_.current(g);
    }

private:
    IpJobState state_ = IpJobState::Reset;
    IpGeneration gen_;
    bool pending_ = false;
    SipJobContext pending_ctx_;
};

} // namespace autovsoc
