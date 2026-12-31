#include "ips/sip/sip_scheduler.h"

namespace autovsoc {

bool SipCommandScheduler::busy() const
{
    return state_ == IpJobState::Accepted || state_ == IpJobState::Busy;
}

bool SipCommandScheduler::accept(SipJobContext &ctx)
{
    if (busy()) {
        return false;
    }
    ctx.generation = gen_.gen;
    pending_ctx_ = ctx;
    pending_ = true;
    state_ = IpJobState::Accepted;
    state_ = IpJobState::Busy;
    return true;
}

bool SipCommandScheduler::take_pending(SipJobContext &out)
{
    if (!pending_) {
        return false;
    }
    out = pending_ctx_;
    pending_ = false;
    return true;
}

void SipCommandScheduler::complete(IpJobState final_state)
{
    state_ = final_state;
}

void SipCommandScheduler::to_idle()
{
    if (!busy()) {
        state_ = IpJobState::Idle;
    }
}

void SipCommandScheduler::reset()
{
    gen_.bump();
    pending_ = false;
    pending_ctx_ = SipJobContext{};
    state_ = IpJobState::Idle;
}

} // namespace autovsoc
