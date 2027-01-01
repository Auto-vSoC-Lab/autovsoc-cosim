#include "smmu/smmu_registers.h"

namespace autovsoc {

namespace {
enum InvErrorCode {
    kInvNone = 0,
    kInvBadOpcode = 1,
    kInvBadField = 2,
    kInvUnknownStream = 3,
    kInvBadAlignment = 4,
    kInvRangeWrap = 5,
    kInvBadPages = 6,
    kInvBusyCommand = 7,
    kInvIncompletePair = 8,
};
} // namespace

SmmuRegisters::SmmuRegisters(SystemMmu *mmu) : mmu_(mmu)
{
    if (mmu_) {
        reset();
    }
}

void SmmuRegisters::reset()
{
    enable_ = false;
    strtab_base_ = 0;
    strtab_bytes_ = 0;
    inv_iova_ = 0;
    inv_pages_ = 0;
    inv_busy_ = false;
    inv_error_ = false;
    inv_code_ = kInvNone;
    inv_complete_pending_ = false;
    configured_ = false;
    requesters_.clear();
    if (mmu_) {
        mmu_->set_enabled(false);
        mmu_->disable_guest_context_table();
        mmu_->reset_transient();
    }
}

void SmmuRegisters::sync_guest_table()
{
    if (mmu_) {
        mmu_->configure_guest_context_table(nullptr, strtab_base_,
                                            strtab_bytes_);
    }
}

bool SmmuRegisters::stream_in_table(uint16_t stream_id) const
{
    return strtab_bytes_ >= 64 && (strtab_bytes_ & 63u) == 0 &&
           (uint64_t)stream_id < (uint64_t)strtab_bytes_ / 64;
}

FaultSnapshot SmmuRegisters::select_fault_snapshot(uint16_t requester_id) const
{
    if (!mmu_) {
        return FaultSnapshot{};
    }
    if (mmu_->faults().has_valid_snapshot(requester_id)) {
        return mmu_->faults().peek(requester_id);
    }
    FaultSnapshot cur;
    cur.valid = mmu_->faults().first_fault_latched();
    cur.record = mmu_->faults().global_record();
    cur.late_count = mmu_->faults().late_count();
    cur.overflow = mmu_->faults().overflow();
    return cur;
}

uint32_t SmmuRegisters::read_low(uint32_t base, uint16_t requester_id)
{
    if (!mmu_) {
        return 0;
    }
    switch (base) {
    case 0x000:
        return enable_ ? 1u : 0u;
    case 0x008:
        return static_cast<uint32_t>(strtab_base_);
    case 0x010:
        return strtab_bytes_;
    case 0x018:
        return 0; // INV_CMD write-only
    case 0x020:
        return static_cast<uint32_t>(inv_iova_);
    case 0x028:
        return inv_pages_;
    case 0x030: {
        uint32_t st = (inv_busy_ ? 1u : 0u) |
                      (inv_error_ ? 2u : 0u) |
                      (static_cast<uint32_t>(inv_code_) << 8);
        if (inv_busy_ && inv_complete_pending_) {
            inv_busy_ = false;
            inv_complete_pending_ = false;
        }
        return st;
    }
    case 0x040: {
        mmu_->faults().snapshot(requester_id);
        uint32_t st = mmu_->faults().first_fault_latched() ? 1u : 0u;
        return st | (st << 1);
    }
    case 0x048: {
        FaultSnapshot s = mmu_->faults().snapshot(requester_id);
        uint32_t v = static_cast<uint32_t>(s.record.reason) & 0xfu;
        v |= (static_cast<uint32_t>(s.record.access) & 3u) << 4;
        v |= (static_cast<uint32_t>(s.record.privilege) & 3u) << 6;
        if (s.record.secure) {
            v |= 1u << 8;
        }
        v |= (static_cast<uint32_t>(s.record.mode) & 3u) << 9;
        return v;
    }
    case 0x050: {
        FaultSnapshot s = select_fault_snapshot(requester_id);
        return static_cast<uint32_t>(s.record.iova);
    }
    case 0x058: {
        FaultSnapshot s = select_fault_snapshot(requester_id);
        return s.record.has_pa ? static_cast<uint32_t>(s.record.pa) : 0u;
    }
    case 0x060: {
        FaultSnapshot s = select_fault_snapshot(requester_id);
        return static_cast<uint32_t>(s.record.stream_id) |
               (static_cast<uint32_t>(s.record.logical_master_id) << 16);
    }
    case 0x068: {
        FaultSnapshot s = select_fault_snapshot(requester_id);
        uint32_t late = s.late_count & 0xffffu;
        return (late << 16) | (s.overflow ? 1u : 0u);
    }
    case 0x070: {
        FaultSnapshot s = mmu_->faults().peek(requester_id);
        return static_cast<uint32_t>(s.epoch) |
               (s.valid ? (1u << 16) : 0u);
    }
    case 0x078:
        return 0; // FAULT_RELEASE write-only
    default:
        return 0;
    }
}

uint32_t SmmuRegisters::read_high(uint32_t base, uint16_t requester_id)
{
    if (!mmu_) {
        return 0;
    }
    switch (base) {
    case 0x008:
        return static_cast<uint32_t>((strtab_base_ >> 32) & 0xffu);
    case 0x020:
        return static_cast<uint32_t>((inv_iova_ >> 32) & 0xffu);
    case 0x050: {
        FaultSnapshot s = select_fault_snapshot(requester_id);
        return static_cast<uint32_t>((s.record.iova >> 32) & 0xffu);
    }
    case 0x058: {
        FaultSnapshot s = select_fault_snapshot(requester_id);
        return s.record.has_pa
            ? static_cast<uint32_t>((s.record.pa >> 32) & 0xffu)
            : 0u;
    }
    case 0x060: {
        FaultSnapshot s = select_fault_snapshot(requester_id);
        return s.record.context_generation;
    }
    default:
        return 0;
    }
}

uint32_t SmmuRegisters::read_reg_req(uint32_t offset, uint16_t requester_id)
{
    if ((offset & 3u) != 0 || offset >= 0x1000) {
        return 0;
    }
    const uint32_t base = offset & ~7u;
    const bool high = (offset & 4u) != 0;
    RequesterState &r = requesters_[requester_id];

    // Any access other than the matching HIGH commit discards a pending LOW.
    r.pending_low = false;
    r.pending_reg = 0;
    r.pending_low_value = 0;

    if (!high) {
        uint32_t low = read_low(base, requester_id);
        r.high_snapshots[base] = read_high(base, requester_id);
        return low;
    }
    auto it = r.high_snapshots.find(base);
    if (it != r.high_snapshots.end()) {
        uint32_t v = it->second;
        r.high_snapshots.erase(it);
        return v;
    }
    return read_high(base, requester_id);
}

void SmmuRegisters::commit_inv_cmd(uint32_t low_word)
{
    if (!mmu_) {
        return;
    }
    if (inv_busy_) {
        inv_error_ = true;
        inv_code_ = kInvBusyCommand;
        return;
    }
    if ((low_word & 0x0000fffcULL) != 0) {
        inv_busy_ = false;
        inv_complete_pending_ = false;
        inv_error_ = true;
        inv_code_ = kInvBadField;
        return;
    }
    const uint32_t opcode = low_word & 3u;
    const uint16_t stream = static_cast<uint16_t>(low_word >> 16);
    bool ok = false;
    uint8_t err = kInvNone;

    switch (opcode) {
    case 0:
        err = kInvBadOpcode;
        break;
    case 1: // ALL
        if (stream != 0) {
            err = kInvBadField;
        } else {
            ok = mmu_->invalidate_all();
            if (!ok) {
                err = kInvUnknownStream;
            }
        }
        break;
    case 2: // CONTEXT
        if (!stream_in_table(stream)) {
            err = kInvUnknownStream;
        } else if (!mmu_->invalidate_context(stream)) {
            err = kInvUnknownStream;
        } else {
            ok = true;
        }
        break;
    case 3: { // RANGE
        if (!stream_in_table(stream)) {
            err = kInvUnknownStream;
            break;
        }
        if ((inv_iova_ & 0xfffull) != 0 || inv_iova_ >= kSmmuAddressLimit) {
            err = kInvBadAlignment;
            break;
        }
        if (inv_pages_ == 0 || inv_pages_ > 1048576u) {
            err = kInvBadPages;
            break;
        }
        if ((uint64_t)inv_pages_ * kSmmuPageSize >
            kSmmuAddressLimit - inv_iova_) {
            err = kInvRangeWrap;
            break;
        }
        if (!mmu_->invalidate_range(stream, inv_iova_, inv_pages_)) {
            err = kInvUnknownStream;
        } else {
            ok = true;
        }
        break;
    }
    default:
        err = kInvBadOpcode;
        break;
    }

    if (!ok) {
        inv_busy_ = false;
        inv_complete_pending_ = false;
        inv_error_ = true;
        inv_code_ = err;
        return;
    }
    inv_error_ = false;
    inv_code_ = kInvNone;
    inv_busy_ = true;
    inv_complete_pending_ = true;
}

void SmmuRegisters::write_reg_req(uint32_t offset, uint32_t value,
                                  uint16_t requester_id)
{
    if ((offset & 3u) != 0 || offset >= 0x1000) {
        return;
    }
    const uint32_t base = offset & ~7u;
    const bool high = (offset & 4u) != 0;
    RequesterState &r = requesters_[requester_id];

    configured_ = true;
    if (base == 0x018) {
        if (!high) {
            r.pending_low = true;
            r.pending_reg = base;
            r.pending_low_value = value;
            return;
        }
        const bool had_pair = r.pending_low && r.pending_reg == base;
        const uint32_t low_word = r.pending_low_value;
        r.pending_low = false;
        r.pending_reg = 0;
        r.pending_low_value = 0;
        if (!had_pair) {
            inv_busy_ = false;
            inv_complete_pending_ = false;
            inv_error_ = true;
            inv_code_ = kInvIncompletePair;
            return;
        }
        if (value != 0) {
            inv_busy_ = false;
            inv_complete_pending_ = false;
            inv_error_ = true;
            inv_code_ = kInvBadField;
            return;
        }
        commit_inv_cmd(low_word);
        return;
    }

    r.pending_low = false;
    r.pending_reg = 0;
    r.pending_low_value = 0;

    if (!mmu_) {
        return;
    }
    switch (base) {
    case 0x000:
        if (!high) {
            enable_ = (value & 1u) != 0;
            mmu_->set_enabled(enable_);
        }
        break;
    case 0x008: {
        uint64_t next = strtab_base_;
        if (high) {
            if ((value & ~0xffu) != 0) {
                break;
            }
            next = (next & 0xffffffffULL) |
                   (static_cast<uint64_t>(value & 0xffu) << 32);
        } else {
            next = (next & ~0xffffffffULL) | value;
        }
        if ((next & ~((1ULL << 40) - 1ULL)) == 0 &&
            (next & 0xfffu) == 0) {
            strtab_base_ = next;
            sync_guest_table();
        }
        break;
    }
    case 0x010:
        if (!high && (value & ~0x1ffffu) == 0 && value >= 64 &&
            value <= 65536 && (value % 64) == 0) {
            strtab_bytes_ = value;
            sync_guest_table();
        }
        break;
    case 0x020:
        if (high) {
            if ((value & ~0xffu) == 0) {
                inv_iova_ = (inv_iova_ & 0xffffffffULL) |
                            (static_cast<uint64_t>(value & 0xffu) << 32);
            }
        } else {
            inv_iova_ = (inv_iova_ & ~0xffffffffULL) | value;
        }
        break;
    case 0x028:
        if (!high) {
            inv_pages_ = value;
        }
        break;
    case 0x040:
        if (!high && (value & 1u) != 0) {
            mmu_->faults().w1c_global();
        }
        break;
    case 0x078:
        if (!high && (value & 1u) != 0) {
            mmu_->faults().release(requester_id);
        }
        break;
    default:
        // INV_STATUS and fault info/records are read-only.
        break;
    }
}

} // namespace autovsoc
