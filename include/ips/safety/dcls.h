#pragma once

#include <cstdint>
#include <functional>
#include <string>

namespace autovsoc {

enum class DclsInputKind : uint32_t {
    InstructionResult = 0,
    Bus = 1,
    Peripheral = 2,
};

enum class DclsReaction : uint32_t {
    LogOnly = 0,
    Irq = 1,
    Isolate = 2,
    ResetDomain = 3,
    SafeState = 4,
};

inline const char *to_string(DclsReaction r)
{
    switch (r) {
    case DclsReaction::LogOnly: return "LOG_ONLY";
    case DclsReaction::Irq: return "IRQ";
    case DclsReaction::Isolate: return "ISOLATE";
    case DclsReaction::ResetDomain: return "RESET_DOMAIN";
    case DclsReaction::SafeState: return "SAFE_STATE";
    }
    return "UNKNOWN";
}

// DCLS Level 1 functional comparator over synthetic input streams (Phase 9).
// Not a silicon/vendor lockstep or real R52 instruction-stream comparator.
// Level 2 real-CPU observation is explicitly gated/UNSUPPORTED without a
// validated QEMU observation interface.
class Dcls {
public:
    static constexpr uint32_t kMaxComparePoints = 1024;

    struct FirstFault {
        bool valid = false;
        uint32_t point_index = 0;
        DclsInputKind kind = DclsInputKind::InstructionResult;
        uint64_t primary = 0;
        uint64_t secondary = 0;
        uint64_t xor_value = 0;
    };

    Dcls();

    bool configure(uint32_t compare_width_bits, uint32_t compare_points,
                   DclsReaction reaction, std::string *err = nullptr);
    uint32_t compare_width_bits() const { return compare_width_bits_; }
    uint32_t compare_points() const { return compare_points_; }
    DclsReaction reaction() const { return reaction_; }

    bool push_pair(uint64_t primary, uint64_t secondary,
                   DclsInputKind kind = DclsInputKind::InstructionResult);
    bool inject_fault(uint32_t point_index, uint64_t primary, uint64_t secondary,
                      DclsInputKind kind = DclsInputKind::Bus);

    bool fault_latched() const { return first_fault_.valid; }
    const FirstFault &first_fault() const { return first_fault_; }
    uint32_t mismatch_count() const { return mismatch_count_; }
    uint32_t comparisons() const { return comparisons_; }
    bool irq() const { return reaction_latched_ && reaction_ != DclsReaction::LogOnly; }
    bool reaction_latched() const { return reaction_latched_; }
    DclsReaction active_reaction() const { return active_reaction_; }
    bool clear_ack();

    // Level 2 real CPU observation/injection interface (gated).
    bool enable_level2_real_cpu(std::string *err = nullptr);
    bool level2_supported() const { return false; }
    uint32_t achieved_level() const { return 1; }

    std::function<void(const FirstFault &, DclsReaction)> on_reaction;

private:
    uint32_t compare_width_bits_ = 8;
    uint32_t compare_points_ = kMaxComparePoints;
    DclsReaction reaction_ = DclsReaction::LogOnly;
    uint32_t comparisons_ = 0;
    uint32_t mismatch_count_ = 0;
    FirstFault first_fault_;
    bool reaction_latched_ = false;
    DclsReaction active_reaction_ = DclsReaction::LogOnly;
};

} // namespace autovsoc
