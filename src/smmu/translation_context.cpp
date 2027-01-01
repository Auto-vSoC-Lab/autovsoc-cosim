#include "smmu/translation_context.h"

#include "smmu/descriptor.h"

namespace autovsoc {

const char *fault_reason_name(FaultReason reason)
{
    switch (reason) {
    case FaultReason::None: return "NONE";
    case FaultReason::SmmuDisabled: return "SMMU_DISABLED";
    case FaultReason::StreamDisabled: return "STREAM_DISABLED";
    case FaultReason::UnmappedStream: return "UNMAPPED_STREAM";
    case FaultReason::DescriptorInvalid: return "DESCRIPTOR_INVALID";
    case FaultReason::PermissionDenied: return "PERMISSION_DENIED";
    case FaultReason::AddressSize: return "ADDRESS_SIZE";
    case FaultReason::WalkerRange: return "WALKER_RANGE";
    case FaultReason::WalkerTargetError: return "WALKER_TARGET_ERROR";
    case FaultReason::Unsupported: return "UNSUPPORTED";
    case FaultReason::IovaRangeDenied: return "IOVA_RANGE_DENIED";
    case FaultReason::PaRegionDenied: return "PA_REGION_DENIED";
    }
    return "UNKNOWN";
}

bool validate_context(const SmmuContext &ctx, std::string *err)
{
    auto fail = [&](const std::string &msg) {
        if (err) *err = msg;
        return false;
    };
    if (ctx.input_width < 32 || ctx.input_width > 40 ||
        ctx.output_width < 32 || ctx.output_width > 40) {
        return fail("context width must be 32..40 bits");
    }
    if (ctx.mode == SmmuMode::Translate) {
        if ((ctx.ttbr & 0x1fffu) != 0) {
            return fail("ttbr must be 8 KiB aligned");
        }
        if ((ctx.walker_base & 0xfffu) != 0 || ctx.walker_size == 0 ||
            (ctx.walker_size & 0xfffu) != 0) {
            return fail("walker window must be 4 KiB aligned/non-zero");
        }
        if (ctx.walker_base >= kSmmuAddressLimit ||
            ctx.walker_size > kSmmuAddressLimit - ctx.walker_base) {
            return fail("walker window outside 40-bit space");
        }
        // The full L0 table (1024 * 8 bytes) must fit in the walker window.
        if (ctx.walker_size < 1024ull * 8ull) {
            return fail("walker window too small for L0 table");
        }
        if (ctx.ttbr < ctx.walker_base ||
            ctx.ttbr - ctx.walker_base > ctx.walker_size - 1024ull * 8ull) {
            return fail("ttbr L0 table outside walker window");
        }
    }
    return true;
}

bool StreamTable::configure(uint16_t stream_id, const SmmuContext &ctx,
                            std::string *err)
{
    if (stream_id >= kMaxStreams) {
        if (err) *err = "stream_id out of table range";
        return false;
    }
    if (!validate_context(ctx, err)) {
        return false;
    }
    entries_[stream_id] = ctx;
    bump_generation(stream_id);
    return true;
}

const SmmuContext *StreamTable::find(uint16_t stream_id) const
{
    auto it = entries_.find(stream_id);
    return it == entries_.end() ? nullptr : &it->second;
}

uint32_t StreamTable::generation(uint16_t stream_id) const
{
    auto it = generations_.find(stream_id);
    return it == generations_.end() ? 0 : it->second;
}

void StreamTable::bump_generation(uint16_t stream_id)
{
    generations_[stream_id]++;
}

void StreamTable::bump_all_generations()
{
    global_generation_++;
    for (auto &kv : generations_) {
        kv.second++;
    }
}

void StreamTable::reset_generations()
{
    generations_.clear();
    global_generation_ = 0;
}

} // namespace autovsoc
