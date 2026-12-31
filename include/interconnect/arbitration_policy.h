#pragma once

#include <cstdint>
#include <map>
#include <vector>

namespace autovsoc {

// Deterministic weighted round-robin arbitration per target.
class ArbitrationPolicy {
public:
    static constexpr uint32_t kMaxWeight = 8;

    void set_weight(uint32_t target_id, uint16_t master_id, uint32_t weight);
    uint32_t weight(uint32_t target_id, uint16_t master_id) const;
    bool pick(uint32_t target_id, const std::vector<uint16_t> &active_masters,
              uint16_t &master_out);
    void reset();

private:
    std::map<uint32_t, std::map<uint16_t, uint32_t>> weights_;
    std::map<uint32_t, std::map<uint16_t, uint32_t>> remaining_;
};

} // namespace autovsoc
