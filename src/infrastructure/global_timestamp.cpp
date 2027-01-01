#include "infrastructure/global_timestamp.h"

#include <systemc>
#include <cmath>

namespace autovsoc {

uint64_t GlobalTimestamp::now_ns() const
{
    const double ns = sc_core::sc_time_stamp().to_seconds() * 1e9;
    uint64_t t = ns <= 0.0 ? 0 : static_cast<uint64_t>(std::llround(ns));
    if (t < last_ns_) {
        t = last_ns_; // monotonic across conversions
    }
    last_ns_ = t;
    tick_count_++;
    return t;
}

uint64_t GlobalTimestamp::capture()
{
    return now_ns();
}

void GlobalTimestamp::set_compare(uint64_t value)
{
    compare_ = value;
    compare_latched_ = false;
}

bool GlobalTimestamp::compare_reached() const
{
    return compare_ != UINT64_MAX && now_ns() >= compare_;
}

bool GlobalTimestamp::poll_compare()
{
    if (compare_latched_ || compare_ == UINT64_MAX) {
        return compare_latched_;
    }
    if (now_ns() >= compare_) {
        compare_latched_ = true;
    }
    return compare_latched_;
}

void GlobalTimestamp::reset()
{
    last_ns_ = 0;
    tick_count_ = 0;
    compare_ = UINT64_MAX;
    compare_latched_ = false;
}

} // namespace autovsoc
