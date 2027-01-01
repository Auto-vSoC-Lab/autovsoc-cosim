#include "ips/peripheral/watchdog.h"

namespace autovsoc {

Watchdog::Watchdog(ResetDomainController *reset, ResetDomain domain)
    : reset_(reset), domain_(domain)
{
}

bool Watchdog::configure(uint64_t timeout_ns, uint64_t window_ns,
                         std::string *err)
{
    if (timeout_ns == 0) {
        if (err) *err = "BAD_CONFIG";
        return false;
    }
    if (window_ns > timeout_ns) {
        if (err) *err = "BAD_CONFIG";
        return false;
    }
    timeout_ns_ = timeout_ns;
    window_ns_ = window_ns;
    elapsed_ns_ = 0;
    return true;
}

bool Watchdog::enable(bool on, std::string *err)
{
    if (on && timeout_ns_ == 0) {
        if (err) *err = "NOT_CONFIGURED";
        return false;
    }
    enabled_ = on;
    elapsed_ns_ = 0;
    timed_out_ = false;
    return true;
}

void Watchdog::trigger_reset()
{
    timed_out_ = true;
    timeout_count_++;
    if (reset_) {
        reset_->request_reset(domain_, nullptr);
    }
}

bool Watchdog::kick(std::string *err)
{
    if (!enabled_) {
        if (err) *err = "NOT_ENABLED";
        return false;
    }
    if (window_ns_ != 0 && elapsed_ns_ < window_ns_) {
        window_violations_++;
        if (err) *err = "WINDOW_VIOLATION";
        trigger_reset();
        return false;
    }
    elapsed_ns_ = 0;
    return true;
}

void Watchdog::advance_ns(uint64_t dt)
{
    if (!enabled_ || timed_out_) {
        return;
    }
    elapsed_ns_ += dt;
    if (timeout_ns_ && elapsed_ns_ >= timeout_ns_) {
        trigger_reset();
    }
}

void Watchdog::reset()
{
    elapsed_ns_ = 0;
    enabled_ = false;
    timed_out_ = false;
    timeout_count_ = 0;
    window_violations_ = 0;
    timeout_ns_ = 0;
    window_ns_ = 0;
}

} // namespace autovsoc
