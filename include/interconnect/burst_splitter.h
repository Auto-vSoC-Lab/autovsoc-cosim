#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "infrastructure/soc_address_map.h"
#include "interconnect/dma_initiator.h"
#include "interconnect/post_translation_policy.h"

namespace autovsoc {

struct BurstSplitterConfig {
    uint32_t max_burst_bytes = 256;
    uint32_t beat_bytes = 16;
    uint32_t max_beats = 16;
};

class BurstSplitter {
public:
    explicit BurstSplitter(const BurstSplitterConfig &config = {});

    // Split a stage-6 physical segment into bursts: never cross a 4 KiB
    // boundary or (when map is non-null) a region/target boundary, and obey
    // max burst/beat/max-beats.
    std::vector<DmaBurst> split(uint64_t address, size_t length,
                               const DmaPayloadHandle &payload,
                               size_t payload_offset, uint64_t request_id,
                               const SocAddressMap *map = nullptr) const;

    uint32_t max_burst_bytes() const { return config_.max_burst_bytes; }
    uint32_t beat_bytes() const { return config_.beat_bytes; }
    uint32_t max_beats() const { return config_.max_beats; }

private:
    BurstSplitterConfig config_;
};

} // namespace autovsoc
