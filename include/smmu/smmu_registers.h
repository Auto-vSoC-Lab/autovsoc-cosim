#pragma once

#include <cstdint>
#include <map>

#include "smmu/system_mmu.h"

namespace autovsoc {

// Guest-visible SystemC SMMU MMIO register block (reduced MMU-L1 ABI).
// All registers are 8-byte-aligned 32-bit LOW/HIGH pairs; staging and
// snapshot state is keyed by the 16-bit requester_id (QWP-1 transport).
class SmmuRegisters {
public:
    explicit SmmuRegisters(SystemMmu *mmu = nullptr);

    void reset();
    uint32_t read_reg_req(uint32_t offset, uint16_t requester_id);
    void write_reg_req(uint32_t offset, uint32_t value, uint16_t requester_id);
    // Legacy 32-bit register accessors default to requester 0.
    uint32_t read_reg(uint32_t offset) { return read_reg_req(offset, 0); }
    void write_reg(uint32_t offset, uint32_t value)
    {
        write_reg_req(offset, value, 0);
    }

    SystemMmu &mmu() { return *mmu_; }
    bool enabled() const { return enable_; }
    bool configured() const { return configured_; }

private:
    struct RequesterState {
        bool pending_low = false;
        uint32_t pending_reg = 0;
        uint32_t pending_low_value = 0;
        std::map<uint32_t, uint32_t> high_snapshots;
    };

    void sync_guest_table();
    void commit_inv_cmd(uint32_t low_word);
    uint32_t read_low(uint32_t base, uint16_t requester_id);
    uint32_t read_high(uint32_t base, uint16_t requester_id);
    bool stream_in_table(uint16_t stream_id) const;
    FaultSnapshot select_fault_snapshot(uint16_t requester_id) const;

    SystemMmu *mmu_;
    bool enable_ = false;
    uint64_t strtab_base_ = 0;
    uint32_t strtab_bytes_ = 0;
    uint64_t inv_iova_ = 0;
    uint32_t inv_pages_ = 0;
    bool inv_busy_ = false;
    bool inv_error_ = false;
    uint8_t inv_code_ = 0;
    bool inv_complete_pending_ = false;
    bool configured_ = false;
    std::map<uint16_t, RequesterState> requesters_;
};

} // namespace autovsoc
