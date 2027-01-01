#include "ips/safety/dcls.h"

namespace autovsoc {

Dcls::Dcls() = default;

bool Dcls::configure(uint32_t compare_width_bits, uint32_t compare_points,
                     DclsReaction reaction, std::string *err)
{
    if (compare_width_bits == 0 || compare_width_bits > 64) {
        if (err) *err = "compare width must be 1..64 bits";
        return false;
    }
    if (compare_points == 0 || compare_points > kMaxComparePoints) {
        if (err) *err = "compare points out of range";
        return false;
    }
    if (static_cast<uint32_t>(reaction) >
        static_cast<uint32_t>(DclsReaction::SafeState)) {
        if (err) *err = "invalid DCLS reaction";
        return false;
    }
    compare_width_bits_ = compare_width_bits;
    compare_points_ = compare_points;
    reaction_ = reaction;
    comparisons_ = 0;
    mismatch_count_ = 0;
    first_fault_ = FirstFault{};
    reaction_latched_ = false;
    active_reaction_ = DclsReaction::LogOnly;
    return true;
}

static bool dcls_push(Dcls &d, uint64_t primary, uint64_t secondary,
                      DclsInputKind kind, uint32_t point_index,
                      std::function<void(const Dcls::FirstFault &, DclsReaction)> cb,
                      Dcls::FirstFault &first_fault, bool &reaction_latched,
                      DclsReaction &active_reaction, uint32_t &comparisons,
                      uint32_t &mismatch_count, uint32_t width,
                      uint32_t max_points, DclsReaction reaction)
{
    (void)d;
    if (point_index >= max_points) {
        return false;
    }
    const uint64_t mask =
        width >= 64 ? ~0ull : ((1ull << width) - 1ull);
    const uint64_t a = primary & mask;
    const uint64_t b = secondary & mask;
    comparisons++;
    if (a == b) {
        return true;
    }
    mismatch_count++;
    if (!first_fault.valid) {
        first_fault.valid = true;
        first_fault.point_index = point_index;
        first_fault.kind = kind;
        first_fault.primary = a;
        first_fault.secondary = b;
        first_fault.xor_value = a ^ b;
        reaction_latched = true;
        active_reaction = reaction;
        if (cb) {
            cb(first_fault, reaction);
        }
    }
    return false;
}

bool Dcls::push_pair(uint64_t primary, uint64_t secondary,
                     DclsInputKind kind)
{
    return dcls_push(*this, primary, secondary, kind, comparisons_,
                     on_reaction, first_fault_, reaction_latched_,
                     active_reaction_, comparisons_, mismatch_count_,
                     compare_width_bits_, compare_points_, reaction_);
}

bool Dcls::inject_fault(uint32_t point_index, uint64_t primary,
                        uint64_t secondary, DclsInputKind kind)
{
    if (point_index >= compare_points_) {
        return false;
    }
    dcls_push(*this, primary, secondary, kind, point_index, on_reaction,
              first_fault_, reaction_latched_, active_reaction_,
              comparisons_, mismatch_count_, compare_width_bits_,
              compare_points_, reaction_);
    return true;
}

bool Dcls::clear_ack()
{
    first_fault_ = FirstFault{};
    reaction_latched_ = false;
    active_reaction_ = DclsReaction::LogOnly;
    mismatch_count_ = 0;
    return true;
}

bool Dcls::enable_level2_real_cpu(std::string *err)
{
    if (err) {
        *err = "UNSUPPORTED: QEMU R52 execution observation interface not available";
    }
    return false;
}

} // namespace autovsoc
