#include "interconnect/arbitration_policy.h"

#include <algorithm>

namespace autovsoc {

void ArbitrationPolicy::set_weight(uint32_t target_id, uint16_t master_id,
                                   uint32_t weight)
{
    if (weight == 0) {
        weight = 1;
    }
    if (weight > kMaxWeight) {
        weight = kMaxWeight;
    }
    weights_[target_id][master_id] = weight;
    remaining_.erase(target_id);
}

uint32_t ArbitrationPolicy::weight(uint32_t target_id,
                                   uint16_t master_id) const
{
    auto t = weights_.find(target_id);
    if (t == weights_.end()) {
        return 1;
    }
    auto m = t->second.find(master_id);
    return m == t->second.end() ? 1 : m->second;
}

bool ArbitrationPolicy::pick(uint32_t target_id,
                             const std::vector<uint16_t> &active_masters,
                             uint16_t &master_out)
{
    if (active_masters.empty()) {
        return false;
    }
    auto &rem = remaining_[target_id];
    if (rem.empty()) {
        for (uint16_t m : active_masters) {
            rem[m] = weight(target_id, m);
        }
    }
    // Prefer an active master with remaining quota in deterministic order.
    for (uint16_t m : active_masters) {
        auto it = rem.find(m);
        if (it == rem.end()) {
            rem[m] = weight(target_id, m);
            it = rem.find(m);
        }
        if (it != rem.end() && it->second > 0) {
            it->second--;
            master_out = m;
            return true;
        }
    }
    // Refill quotas and retry.
    for (uint16_t m : active_masters) {
        rem[m] = weight(target_id, m);
    }
    for (uint16_t m : active_masters) {
        auto it = rem.find(m);
        if (it != rem.end() && it->second > 0) {
            it->second--;
            master_out = m;
            return true;
        }
    }
    return false;
}

void ArbitrationPolicy::reset()
{
    remaining_.clear();
}

} // namespace autovsoc
