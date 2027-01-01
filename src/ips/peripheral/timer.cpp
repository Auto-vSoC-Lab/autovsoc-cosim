#include "ips/peripheral/timer.h"

namespace autovsoc {

SystemTimer::SystemTimer(GlobalTimestamp *ts) : ts_(ts)
{
}

bool SystemTimer::configure(uint64_t period_ns, bool periodic,
                            std::string *err)
{
    if (period_ns == 0) {
        if (err) *err = "BAD_CONFIG";
        return false;
    }
    period_ns_ = period_ns;
    periodic_ = periodic;
    return true;
}

void SystemTimer::start()
{
    if (!ts_ || period_ns_ == 0) {
        return;
    }
    start_ns_ = ts_->capture();
    next_ns_ = start_ns_ + period_ns_;
    running_ = true;
}

void SystemTimer::stop()
{
    running_ = false;
}

bool SystemTimer::poll()
{
    if (!running_ || !ts_) {
        return false;
    }
    const uint64_t now = ts_->capture();
    if (now < next_ns_) {
        return false;
    }
    events_++;
    if (periodic_) {
        while (next_ns_ <= now) {
            next_ns_ += period_ns_;
        }
    } else {
        running_ = false;
    }
    return true;
}

void SystemTimer::reset()
{
    period_ns_ = 0;
    start_ns_ = next_ns_ = 0;
    periodic_ = true;
    running_ = false;
    events_ = 0;
}

} // namespace autovsoc
