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

void SystemMmu::reset_transient()
{
    tlb_.invalidate_all();
    streams_.reset_generations();
    faults_.reset();
    page_walks_ = 0;
}

bool SystemMmu::read_guest_context(uint16_t stream_id, SmmuContext &ctx,
                                   FaultReason &reason) const
{
    reason = FaultReason::None;
    if (!guest_mode_ || walker_mem_ == nullptr) {
        reason = FaultReason::UnmappedStream;
        return false;
    }
    if (strtab_bytes_ < 64 || (strtab_bytes_ & 63u) != 0 ||
        (strtab_base_ & 0xfffu) != 0 ||
        (uint64_t)stream_id >= (uint64_t)strtab_bytes_ / 64) {
        reason = FaultReason::UnmappedStream;
        return false;
    }
    uint64_t addr = strtab_base_ + (uint64_t)stream_id * 64ull;
    if (addr >= kSmmuAddressLimit || 64 > kSmmuAddressLimit - addr) {
        reason = FaultReason::WalkerRange;
        return false;
    }
    uint8_t raw[64] = {};
    if (!walker_mem_->read(addr, raw, sizeof raw)) {
        reason = FaultReason::WalkerTargetError;
        return false;
    }
    bool all_zero = true;
    for (uint8_t b : raw) {
        if (b != 0) {
            all_zero = false;
            break;
        }
    }
    if (all_zero) {
        reason = FaultReason::UnmappedStream;
        return false;
    }
    auto rd64 = [&](unsigned off) {
        uint64_t v = 0;
        for (unsigned i = 0; i < 8; ++i) {
            v |= (uint64_t)raw[off + i] << (8u * i);
        }
        return v;
    };
    uint64_t cfg = rd64(0);
    uint64_t ttbr = rd64(8);
    uint64_t wbase = rd64(16);
    uint64_t wsize = rd64(24);
    uint64_t widths = rd64(32);
    for (unsigned off = 40; off < 64; ++off) {
        if (raw[off] != 0) {
            reason = FaultReason::DescriptorInvalid;
            return false;
        }
    }
    if ((cfg & ~0xffULL) != 0) {
        reason = FaultReason::DescriptorInvalid;
        return false;
    }
    uint32_t mode = (uint32_t)((cfg >> 1) & 3u);
    if (mode == 3u) {
        reason = FaultReason::DescriptorInvalid;
        return false;
    }
    SmmuContext c;
    c.enabled = (cfg & 1u) != 0;
    c.mode = mode == 0u ? SmmuMode::Abort :
             mode == 1u ? SmmuMode::Bypass : SmmuMode::Translate;
    c.fiq_en = ((cfg >> 3) & 1u) != 0;
    c.sec_allowed = (uint8_t)((cfg >> 4) & 3u);
    c.r_perm = ((cfg >> 6) & 1u) != 0;
    c.w_perm = ((cfg >> 7) & 1u) != 0;
    if ((ttbr >> 40) != 0 || (ttbr & 0x1fffu) != 0 ||
        (wbase >> 40) != 0 || (wbase & 0xfffu) != 0 ||
        (wsize >> 40) != 0 || (wsize & 0xfffu) != 0 ||
        (widths >> 16) != 0) {
        reason = FaultReason::DescriptorInvalid;
        return false;
    }
    uint32_t inw = (uint32_t)(widths & 0xffu);
    uint32_t outw = (uint32_t)((widths >> 8) & 0xffu);
    if (inw == 0) {
        inw = 40;
    }
    if (outw == 0) {
        outw = 40;
    }
    if (inw < 32 || inw > 40 || outw < 32 || outw > 40) {
        reason = FaultReason::DescriptorInvalid;
        return false;
    }
    c.ttbr = ttbr;
    c.walker_base = wbase;
    c.walker_size = wsize;
    c.input_width = (uint8_t)inw;
    c.output_width = (uint8_t)outw;
    if (c.mode == SmmuMode::Translate && !validate_context(c, nullptr)) {
        reason = FaultReason::DescriptorInvalid;
        return false;
    }
    ctx = c;
    return true;
}

bool SystemMmu::invalidate_all()
{
    streams_.bump_all_generations();
    tlb_.invalidate_all();
    return true;
}

bool SystemMmu::invalidate_context(uint16_t stream_id, std::string *err)
{
    bool known = guest_mode_
        ? (strtab_bytes_ >= 64 && (strtab_bytes_ & 63u) == 0 &&
           (uint64_t)stream_id < (uint64_t)strtab_bytes_ / 64)
        : (stream_id < StreamTable::kMaxStreams &&
           streams_.find(stream_id) != nullptr);
    if (!known) {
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
    bool known = guest_mode_
        ? (strtab_bytes_ >= 64 && (strtab_bytes_ & 63u) == 0 &&
           (uint64_t)stream_id < (uint64_t)strtab_bytes_ / 64)
        : (stream_id < StreamTable::kMaxStreams &&
           streams_.find(stream_id) != nullptr);
    if (!known) {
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
    } else if (reason == FaultReason::SmmuDisabled) {
        rec.mode = 3; /* disabled */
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
    /* Stage 3 splits at 4 KiB boundaries but the first segment of a
     * transaction may start at a non-page-aligned offset. */
    if (length > kSmmuPageSize ||
        static_cast<uint64_t>(length) > kSmmuPageSize - (iova & 0xfffull)) {
        reason = FaultReason::AddressSize;
        record_fault(nullptr, stream_id, iova, reason, attrs, 0, false);
        return false;
    }
    SmmuContext guest_ctx;
    const SmmuContext *ctx;
    if (guest_mode_) {
        FaultReason ctx_reason = FaultReason::None;
        if (!read_guest_context(stream_id, guest_ctx, ctx_reason)) {
            reason = ctx_reason;
            record_fault(nullptr, stream_id, iova, reason, attrs, 0, false);
            return false;
        }
        ctx = &guest_ctx;
    } else {
        ctx = streams_.find(stream_id);
    }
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
