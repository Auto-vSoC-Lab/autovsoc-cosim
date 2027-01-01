#pragma once

#include <cstdint>
#include <map>

#include "smmu/translation_context.h"

namespace autovsoc {

struct FaultRecord {
    FaultReason reason = FaultReason::None;
    uint16_t stream_id = 0;
    uint16_t logical_master_id = 0;
    uint64_t iova = 0;
    uint64_t pa = 0;
    bool has_pa = false;
    bool secure = false;
    uint8_t access = 0;    // 0 read, 1 write
    uint8_t privilege = 0; // 0 user, 1 privileged
    uint8_t mode = 0;      // 0 bypass, 1 translate, 2 abort, 3 disabled
    uint32_t context_generation = 0;
};

struct FaultSnapshot {
    bool valid = false;
    uint16_t epoch = 0;
    FaultRecord record;
    uint32_t late_count = 0;
    bool overflow = false;
};

class FaultQueue {
public:
    bool first_fault_latched() const { return latched_; }
    const FaultRecord &global_record() const { return record_; }
    uint32_t late_count() const { return late_count_; }
    bool overflow() const { return overflow_; }
    void latch(const FaultRecord &record);
    FaultSnapshot snapshot(uint16_t requester_id);
    FaultSnapshot peek(uint16_t requester_id) const;
    bool has_valid_snapshot(uint16_t requester_id) const;
    bool release(uint16_t requester_id);
    void w1c_global();
    void reset();
    uint32_t fault_count() const { return fault_count_; }

private:
    bool latched_ = false;
    FaultRecord record_;
    uint32_t late_count_ = 0;
    bool overflow_ = false;
    uint32_t fault_count_ = 0;
    std::map<uint16_t, FaultSnapshot> snapshots_;
};

} // namespace autovsoc
