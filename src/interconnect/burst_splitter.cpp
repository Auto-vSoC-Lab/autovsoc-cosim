#include "interconnect/burst_splitter.h"

#include <algorithm>

namespace autovsoc {

BurstSplitter::BurstSplitter(const BurstSplitterConfig &config)
    : config_(config)
{
    if (config_.max_burst_bytes == 0) config_.max_burst_bytes = 256;
    if (config_.beat_bytes == 0) config_.beat_bytes = 16;
    if (config_.max_beats == 0) config_.max_beats = 16;
}

std::vector<DmaBurst> BurstSplitter::split(uint64_t address, size_t length,
                                           const DmaPayloadHandle &payload,
                                           size_t payload_offset,
                                           uint64_t request_id,
                                           const SocAddressMap *map) const
{
    std::vector<DmaBurst> out;
    uint64_t addr = address;
    size_t remaining = length;
    size_t off = payload_offset;
    uint64_t burst_id = 0;
    const uint64_t max_by_beats =
        static_cast<uint64_t>(config_.beat_bytes) * config_.max_beats;
    const uint64_t max_chunk =
        std::min<uint64_t>(config_.max_burst_bytes, max_by_beats);

    while (remaining != 0) {
        uint64_t limit = max_chunk;
        const uint64_t page_left = 4096ull - (addr & 0xfffull);
        limit = std::min(limit, page_left);
        if (map != nullptr) {
            const AddressRegion *region = map->find_by_address(addr);
            if (region != nullptr) {
                const uint64_t region_left = region->size - (addr - region->base);
                limit = std::min(limit, region_left);
            }
        }
        if (limit == 0) {
            limit = 1;
        }
        const size_t chunk = static_cast<size_t>(
            std::min<uint64_t>(remaining, limit));
        DmaBurst b;
        b.address = addr;
        b.payload_offset = off;
        b.length = chunk;
        b.payload = payload;
        b.request_id = request_id;
        b.burst_id = burst_id++;
        if (map != nullptr) {
            const AddressRegion *region = map->find_by_address(addr);
            if (region != nullptr) {
                b.region_id = region->id;
            }
        }
        out.push_back(std::move(b));
        addr += chunk;
        off += chunk;
        remaining -= chunk;
    }
    return out;
}

} // namespace autovsoc
