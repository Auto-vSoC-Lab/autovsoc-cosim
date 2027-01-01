#include "smmu/fault_queue.h"

namespace autovsoc {

void FaultQueue::latch(const FaultRecord &record)
{
    fault_count_++;
    if (!latched_) {
        latched_ = true;
        record_ = record;
        late_count_ = 0;
        overflow_ = false;
        return;
    }
    if (late_count_ < 0xffffu) {
        late_count_++;
    }
    overflow_ = true;
}

FaultSnapshot FaultQueue::snapshot(uint16_t requester_id)
{
    FaultSnapshot &s = snapshots_[requester_id];
    if (s.valid) {
        return s;
    }
    if (!latched_) {
        return FaultSnapshot{};
    }
    s.epoch = static_cast<uint16_t>(s.epoch + 1);
    if (s.epoch == 0) {
        s.epoch = 1;
    }
    s.valid = true;
    s.record = record_;
    s.late_count = late_count_;
    s.overflow = overflow_;
    return s;
}

FaultSnapshot FaultQueue::peek(uint16_t requester_id) const
{
    auto it = snapshots_.find(requester_id);
    return it == snapshots_.end() ? FaultSnapshot{} : it->second;
}

bool FaultQueue::has_valid_snapshot(uint16_t requester_id) const
{
    auto it = snapshots_.find(requester_id);
    return it != snapshots_.end() && it->second.valid;
}

bool FaultQueue::release(uint16_t requester_id)
{
    auto it = snapshots_.find(requester_id);
    if (it == snapshots_.end()) {
        return false;
    }
    it->second.valid = false;
    return true;
}

void FaultQueue::w1c_global()
{
    latched_ = false;
    late_count_ = 0;
    overflow_ = false;
    record_ = FaultRecord{};
    // Active per-requester snapshots are intentionally preserved.
}

void FaultQueue::reset()
{
    latched_ = false;
    record_ = FaultRecord{};
    late_count_ = 0;
    overflow_ = false;
    fault_count_ = 0;
    snapshots_.clear();
}

} // namespace autovsoc
