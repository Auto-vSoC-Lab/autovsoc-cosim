#include "smmu/page_table_walker.h"

#include "smmu/descriptor.h"

namespace autovsoc {

bool PageTableWalker::read_descriptor(uint64_t addr, uint64_t &raw,
                                      FaultReason &reason)
{
    if (memory_ == nullptr) {
        reason = FaultReason::WalkerTargetError;
        return false;
    }
    if ((addr & 7ULL) != 0) {
        reason = FaultReason::WalkerRange;
        return false;
    }
    uint8_t buf[8] = {};
    if (!memory_->read(addr, buf, sizeof(buf))) {
        reason = FaultReason::WalkerTargetError;
        return false;
    }
    raw = 0;
    for (unsigned i = 0; i < 8; ++i) {
        raw |= static_cast<uint64_t>(buf[i]) << (8u * i);
    }
    return true;
}

bool PageTableWalker::walk(const SmmuContext &ctx, uint16_t,
                           uint64_t iova, const DmaAttributes &attrs,
                           uint64_t &pa, FaultReason &reason,
                           SmmuLeaf *leaf_out)
{
    reason = FaultReason::None;
    pa = 0;
    if (!validate_context(ctx, nullptr)) {
        reason = FaultReason::DescriptorInvalid;
        return false;
    }
    if (ctx.mode == SmmuMode::Abort || !ctx.enabled) {
        reason = FaultReason::StreamDisabled;
        return false;
    }
    if (ctx.mode == SmmuMode::Bypass) {
        reason = FaultReason::Unsupported;
        return false;
    }
    if (attrs.access_type == DmaAccessType::Write && !ctx.w_perm) {
        reason = FaultReason::PermissionDenied;
        return false;
    }
    if (attrs.access_type == DmaAccessType::Read && !ctx.r_perm) {
        reason = FaultReason::PermissionDenied;
        return false;
    }
    if (ctx.input_width < 40 &&
        (iova >> ctx.input_width) != 0) {
        reason = FaultReason::AddressSize;
        return false;
    }
    if (!memory_) {
        reason = FaultReason::WalkerTargetError;
        return false;
    }
    auto in_walker_range = [&](uint64_t addr) {
        return ctx.walker_size != 0 && addr >= ctx.walker_base &&
               addr - ctx.walker_base <= ctx.walker_size - 8;
    };
    auto in_strtab = [&](uint64_t addr) {
        (void)addr;
        return true; // stream table access is host-side in this reduced model
    };
    (void)in_strtab;

    uint64_t l0_pa = ctx.ttbr;
    if (!in_walker_range(l0_pa)) {
        reason = FaultReason::WalkerRange;
        return false;
    }
    const uint32_t l0_idx = static_cast<uint32_t>((iova >> 30) & 0x3ffu);
    const uint32_t l1_idx = static_cast<uint32_t>((iova >> 21) & 0x1ffu);
    const uint32_t l2_idx = static_cast<uint32_t>((iova >> 12) & 0x1ffu);
    const uint64_t l0_desc_pa = l0_pa + l0_idx * 8ULL;
    if (!in_walker_range(l0_desc_pa)) {
        reason = FaultReason::WalkerRange;
        return false;
    }
    uint64_t raw = 0;
    if (!read_descriptor(l0_desc_pa, raw, reason)) {
        return false;
    }
    uint64_t l1_pa = 0;
    if (!decode_table_descriptor(raw, l1_pa)) {
        reason = FaultReason::DescriptorInvalid;
        return false;
    }
    if (!in_walker_range(l1_pa + l1_idx * 8ULL)) {
        reason = FaultReason::WalkerRange;
        return false;
    }
    if (!read_descriptor(l1_pa + l1_idx * 8ULL, raw, reason)) {
        return false;
    }
    uint64_t l2_pa = 0;
    if (!decode_table_descriptor(raw, l2_pa)) {
        reason = FaultReason::DescriptorInvalid;
        return false;
    }
    if (!in_walker_range(l2_pa + l2_idx * 8ULL)) {
        reason = FaultReason::WalkerRange;
        return false;
    }
    if (!read_descriptor(l2_pa + l2_idx * 8ULL, raw, reason)) {
        return false;
    }
    SmmuLeaf leaf;
    if (!decode_leaf_descriptor(raw, leaf)) {
        reason = FaultReason::DescriptorInvalid;
        return false;
    }
    if (leaf.pa_page >= kSmmuAddressLimit) {
        reason = FaultReason::AddressSize;
        return false;
    }
    if (!leaf.r && !leaf.w) {
        reason = FaultReason::PermissionDenied;
        return false;
    }
    if (attrs.access_type == DmaAccessType::Write && !leaf.w) {
        reason = FaultReason::PermissionDenied;
        return false;
    }
    if (attrs.access_type == DmaAccessType::Read && !leaf.r) {
        reason = FaultReason::PermissionDenied;
        return false;
    }
    if (attrs.privilege == PrivilegeLevel::User && !leaf.user) {
        reason = FaultReason::PermissionDenied;
        return false;
    }
    if (attrs.security == SecurityState::Secure && !leaf.secure) {
        reason = FaultReason::PermissionDenied;
        return false;
    }
    if (attrs.security == SecurityState::NonSecure && !leaf.non_secure) {
        reason = FaultReason::PermissionDenied;
        return false;
    }
    if (attrs.security == SecurityState::Secure &&
        (ctx.sec_allowed & 1u) == 0) {
        reason = FaultReason::PermissionDenied;
        return false;
    }
    if (attrs.security == SecurityState::NonSecure &&
        (ctx.sec_allowed & 2u) == 0) {
        reason = FaultReason::PermissionDenied;
        return false;
    }
    pa = leaf.pa_page | (iova & 0xfffull);
    if (ctx.output_width < 40 && (pa >> ctx.output_width) != 0) {
        reason = FaultReason::AddressSize;
        return false;
    }
    if (leaf_out != nullptr) {
        *leaf_out = leaf;
    }
    return true;
}

} // namespace autovsoc
