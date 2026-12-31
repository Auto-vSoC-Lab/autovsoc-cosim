#pragma once

#include <cstdint>
#include <vector>

namespace autovsoc {

struct TlbEntry {
    uint16_t stream_id = 0;
    uint64_t iova_page = 0;
    uint64_t pa_page = 0;
    bool r = false;
    bool w = false;
    bool user = false;
    bool secure = false;
    bool non_secure = false;
    uint32_t global_generation = 0;
    uint32_t context_generation = 0;
};

class Tlb {
public:
    bool lookup(uint16_t stream_id, uint64_t iova_page, uint32_t global_gen,
                uint32_t context_gen, TlbEntry &out) const;
    void insert(const TlbEntry &entry);
    void invalidate_all();
    void invalidate_stream(uint16_t stream_id);
    void invalidate_range(uint16_t stream_id, uint64_t iova_start,
                          uint64_t pages);
    size_t size() const { return entries_.size(); }
    uint64_t hits() const { return hits_; }
    uint64_t misses() const { return misses_; }

private:
    std::vector<TlbEntry> entries_;
    mutable uint64_t hits_ = 0;
    mutable uint64_t misses_ = 0;
};

} // namespace autovsoc
