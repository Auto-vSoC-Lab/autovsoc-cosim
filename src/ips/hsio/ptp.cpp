#include "ips/hsio/ptp.h"

namespace autovsoc {

PtpClock::PtpClock(GlobalTimestamp *ts) : ts_(ts)
{
}

uint64_t PtpClock::capture_tx(uint32_t frame_id)
{
    const uint64_t now = ts_ ? ts_->capture() : 0;
    tx_[frame_id] = now;
    return now;
}

uint64_t PtpClock::capture_rx(uint32_t frame_id)
{
    const uint64_t now = ts_ ? ts_->capture() : 0;
    rx_[frame_id] = now;
    return now;
}

bool PtpClock::tx_time(uint32_t frame_id, uint64_t *ns) const
{
    auto it = tx_.find(frame_id);
    if (it == tx_.end() || !ns) return false;
    *ns = it->second;
    return true;
}

bool PtpClock::rx_time(uint32_t frame_id, uint64_t *ns) const
{
    auto it = rx_.find(frame_id);
    if (it == rx_.end() || !ns) return false;
    *ns = it->second;
    return true;
}

void PtpClock::set_compare(uint64_t ns)
{
    compare_ = ns;
}

bool PtpClock::compare_reached() const
{
    return ts_ && compare_ != UINT64_MAX && ts_->now_ns() >= compare_;
}

void PtpClock::reset()
{
    tx_.clear();
    rx_.clear();
    compare_ = UINT64_MAX;
}

} // namespace autovsoc
