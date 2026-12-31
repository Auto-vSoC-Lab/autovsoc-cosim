#include "smmu/system_mmu.h"

#include "smmu/descriptor.h"

namespace autovsoc {

namespace {
DmaError fault_to_dma(FaultReason reason)
{
    switch (reason) {
    case FaultReason::None:
    case FaultReason::SmmuDisabled:
    case FaultReason::StreamDisabled:
    case FaultReason::UnmappedStream:
    case FaultReason::DescriptorInvalid:
    case FaultReason::PermissionDenied:
    case FaultReason::Unsupported:
    case FaultReason::IovaRangeDenied:
    case FaultReason::PaRegionDenied:
        return DmaError::ConfigError;
    case FaultReason::AddressSize:
    case FaultReason::WalkerRange:
    case FaultReason::WalkerTargetError:
        return DmaError::RangeError;
    }
    return DmaError::ConfigError;
}
} // namespace

bool SystemMmu::configure_stream(uint16_t stream_id, const SmmuContext &ctx,
                                 std::string *err)
{
    return streams_.configure(stream_id, ctx, err);
}

bool SystemMmu::invalidate_all()
{
    streams_.bump_all_generations();
    tlb_.invalidate_all();
    return true;
}

bool SystemMmu::invalidate_context(uint16_t stream_id, std::string *err)
{
    if (stream_id >= StreamTable::kMaxStreams ||
        streams_.find(stream_id) == nullptr) {
        if (err) *err = "unknown stream";
        return false;
    }
    streams_.bump_generation(stream_id);
    tlb_.invalidate_stream(stream_id);
    return true;
}

bool SystemMmu::invalidate_range(uint16_t stream_id, uint64_t iova,
                                 uint64_t pages, std::string *err)
{
    if (stream_id >= StreamTable::kMaxStreams ||
        streams_.find(stream_id) == nullptr) {
        if (err) *err = "unknown stream";
        return false;
    }
    if ((iova & 0xfffull) != 0 || iova >= kSmmuAddressLimit) {
        if (err) *err = "bad iova alignment/range";
        return false;
    }
    if (pages == 0 || pages > 1048576ull) {
        if (err) *err = "bad page count";
        return false;
    }
    if (pages * kSmmuPageSize > kSmmuAddressLimit - iova) {
        if (err) *err = "range wrap";
        return false;
    }
    tlb_.invalidate_range(stream_id, iova, pages);
    return true;
}

void SystemMmu::record_fault(const SmmuContext *ctx, uint16_t stream_id,
                             uint64_t iova, FaultReason reason,
                             const DmaAttributes &attrs, uint64_t pa,
                             bool has_pa)
{
    FaultRecord rec;
    rec.reason = reason;
    rec.stream_id = stream_id;
    rec.logical_master_id = attrs.logical_master_id;
    rec.iova = iova;
    rec.pa = pa;
    rec.has_pa = has_pa;
    rec.secure = attrs.security == SecurityState::Secure;
    rec.access = attrs.access_type == DmaAccessType::Write ? 1 : 0;
    rec.privilege = attrs.privilege == PrivilegeLevel::Privileged ? 1 : 0;
    if (ctx != nullptr) {
        rec.mode = ctx->mode == SmmuMode::Bypass ? 0 :
                   ctx->mode == SmmuMode::Translate ? 1 :
                   ctx->mode == SmmuMode::Abort ? 2 : 3;
        rec.context_generation = streams_.generation(stream_id);
    }
    faults_.latch(rec);
}

DmaError SystemMmu::translate(const DmaRequest &request, uint64_t address,
                              size_t length, uint64_t &out_address)
{
    uint16_t requester = request.attributes.requester_id
        ? request.attributes.requester_id : request.attributes.logical_master_id;
    FaultReason reason = FaultReason::None;
    if (!translate_addr_for_requester(request.attributes.stream_id, address,
                                      length, request.attributes, requester,
                                      out_address, reason)) {
        return fault_to_dma(reason);
    }
    return DmaError::Ok;
}

bool SystemMmu::translate_addr(uint16_t stream_id, uint64_t iova,
                               size_t length, const DmaAttributes &attrs,
                               uint64_t &pa, FaultReason &reason)
{
    return translate_addr_for_requester(stream_id, iova, length, attrs, 0, pa,
                                        reason);
}

bool SystemMmu::translate_addr_for_requester(uint16_t stream_id, uint64_t iova,
                                             size_t length,
                                             const DmaAttributes &attrs,
                                             uint16_t requester_id,
                                             uint64_t &pa,
                                             FaultReason &reason)
{
    (void)requester_id;
    reason = FaultReason::None;
    pa = 0;
    if (!enabled_) {
        reason = FaultReason::SmmuDisabled;
        record_fault(nullptr, stream_id, iova, reason, attrs, 0, false);
        return false;
    }
    if ((iova & 0xfffull) != 0 || length > kSmmuPageSize ||
        static_cast<uint64_t>(length) > kSmmuPageSize - (iova & 0xfffull)) {
        reason = FaultReason::AddressSize;
        record_fault(nullptr, stream_id, iova, reason, attrs, 0, false);
        return false;
    }
    const SmmuContext *ctx = streams_.find(stream_id);
    if (ctx == nullptr) {
        reason = FaultReason::UnmappedStream;
        record_fault(nullptr, stream_id, iova, reason, attrs, 0, false);
        return false;
    }
    if (!ctx->enabled || ctx->mode == SmmuMode::Abort) {
        reason = FaultReason::StreamDisabled;
        record_fault(ctx, stream_id, iova, reason, attrs, 0, false);
        return false;
    }
    if (attrs.access_type == DmaAccessType::Write && !ctx->w_perm) {
        reason = FaultReason::PermissionDenied;
        record_fault(ctx, stream_id, iova, reason, attrs, 0, false);
        return false;
    }
    if (attrs.access_type == DmaAccessType::Read && !ctx->r_perm) {
        reason = FaultReason::PermissionDenied;
        record_fault(ctx, stream_id, iova, reason, attrs, 0, false);
        return false;
    }
    if (attrs.security == SecurityState::Secure && (ctx->sec_allowed & 1u) == 0) {
        reason = FaultReason::PermissionDenied;
        record_fault(ctx, stream_id, iova, reason, attrs, 0, false);
        return false;
    }
    if (attrs.security == SecurityState::NonSecure &&
        (ctx->sec_allowed & 2u) == 0) {
        reason = FaultReason::PermissionDenied;
        record_fault(ctx, stream_id, iova, reason, attrs, 0, false);
        return false;
    }
    if (ctx->mode == SmmuMode::Bypass) {
        if ((ctx->input_width < 40 && (iova >> ctx->input_width) != 0) ||
            (ctx->output_width < 40 && (iova >> ctx->output_width) != 0)) {
            reason = FaultReason::AddressSize;
            record_fault(ctx, stream_id, iova, reason, attrs, 0, false);
            return false;
        }
        pa = iova;
        return true;
    }

    const uint32_t global_gen = streams_.global_generation();
    const uint32_t ctx_gen = streams_.generation(stream_id);
    TlbEntry entry;
    if (tlb_.lookup(stream_id, iova & ~0xfffull, global_gen, ctx_gen, entry)) {
        if (attrs.access_type == DmaAccessType::Write && !entry.w) {
            reason = FaultReason::PermissionDenied;
            record_fault(ctx, stream_id, iova, reason, attrs, 0, false);
            return false;
        }
        if (attrs.access_type == DmaAccessType::Read && !entry.r) {
            reason = FaultReason::PermissionDenied;
            record_fault(ctx, stream_id, iova, reason, attrs, 0, false);
            return false;
        }
        if (attrs.privilege == PrivilegeLevel::User && !entry.user) {
            reason = FaultReason::PermissionDenied;
            record_fault(ctx, stream_id, iova, reason, attrs, 0, false);
            return false;
        }
        if (attrs.security == SecurityState::Secure && !entry.secure) {
            reason = FaultReason::PermissionDenied;
            record_fault(ctx, stream_id, iova, reason, attrs, 0, false);
            return false;
        }
        if (attrs.security == SecurityState::NonSecure && !entry.non_secure) {
            reason = FaultReason::PermissionDenied;
            record_fault(ctx, stream_id, iova, reason, attrs, 0, false);
            return false;
        }
        pa = entry.pa_page | (iova & 0xfffull);
        return true;
    }

    page_walks_++;
    FaultReason walk_reason = FaultReason::None;
    uint64_t walked_pa = 0;
    SmmuLeaf leaf;
    if (!walker_.walk(*ctx, stream_id, iova, attrs, walked_pa, walk_reason,
                      &leaf)) {
        reason = walk_reason;
        record_fault(ctx, stream_id, iova, reason, attrs, 0, false);
        return false;
    }
    // Cache the translated page with the leaf permission snapshot.
    TlbEntry te;
    te.stream_id = stream_id;
    te.iova_page = iova & ~0xfffull;
    te.pa_page = walked_pa & ~0xfffull;
    te.r = leaf.r && ctx->r_perm;
    te.w = leaf.w && ctx->w_perm;
    te.user = leaf.user;
    te.secure = leaf.secure;
    te.non_secure = leaf.non_secure;
    te.global_generation = global_gen;
    te.context_generation = ctx_gen;
    tlb_.insert(te);
    pa = walked_pa;
    return true;
}

} // namespace autovsoc
