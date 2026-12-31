#pragma once

#include <cstdint>
#include <map>
#include <string>

#include "common/soc_types.h"

namespace autovsoc {

enum class SmmuMode { Abort, Bypass, Translate };

enum class FaultReason {
    None,
    SmmuDisabled,
    StreamDisabled,
    UnmappedStream,
    DescriptorInvalid,
    PermissionDenied,
    AddressSize,
    WalkerRange,
    WalkerTargetError,
    Unsupported,
    IovaRangeDenied,
    PaRegionDenied
};

const char *fault_reason_name(FaultReason reason);

struct SmmuContext {
    bool enabled = false;
    SmmuMode mode = SmmuMode::Abort;
    bool fiq_en = false;
    // bits: 1 = secure allowed, 2 = non-secure allowed.
    uint8_t sec_allowed = 0;
    bool r_perm = false;
    bool w_perm = false;
    uint64_t ttbr = 0;       // L0 root table PA, 8 KiB aligned
    uint64_t walker_base = 0;
    uint64_t walker_size = 0;
    uint8_t input_width = 40;
    uint8_t output_width = 40;
};

bool validate_context(const SmmuContext &ctx, std::string *err = nullptr);

class StreamTable {
public:
    static constexpr uint16_t kMaxStreams = 1024;

    bool configure(uint16_t stream_id, const SmmuContext &ctx,
                   std::string *err = nullptr);
    const SmmuContext *find(uint16_t stream_id) const;
    uint32_t generation(uint16_t stream_id) const;
    void bump_generation(uint16_t stream_id);
    void bump_all_generations();
    uint32_t global_generation() const { return global_generation_; }
    void reset_generations();
    const std::map<uint16_t, SmmuContext> &entries() const { return entries_; }

private:
    std::map<uint16_t, SmmuContext> entries_;
    std::map<uint16_t, uint32_t> generations_;
    uint32_t global_generation_ = 0;
};

} // namespace autovsoc
