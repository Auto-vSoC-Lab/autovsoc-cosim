#pragma once

#include <cstdint>
#include <map>
#include <string>

namespace autovsoc {

// Shared cache/performance abstraction (Phase 8): counters only, not a
// coherent data cache and no hardware coherency claim.
class Slc {
public:
    static constexpr uint32_t kDefaultLines = 64;

    explicit Slc(uint32_t lines = kDefaultLines);

    void configure(uint32_t lines, uint32_t line_bytes = 64);
    bool lookup(uint64_t addr, uint32_t bytes, bool is_write);
    void invalidate();
    void reset();

    uint32_t lines() const { return lines_; }
    uint32_t line_bytes() const { return line_bytes_; }
    uint64_t hits() const { return hits_; }
    uint64_t misses() const { return misses_; }
    uint64_t writes() const { return writes_; }
    uint64_t bytes_served() const { return bytes_served_; }

private:
    uint32_t lines_ = kDefaultLines;
    uint32_t line_bytes_ = 64;
    std::map<uint64_t, uint64_t> tags_; // set index -> tag (direct-mapped perf model)
    uint64_t hits_ = 0;
    uint64_t misses_ = 0;
    uint64_t writes_ = 0;
    uint64_t bytes_served_ = 0;
};

} // namespace autovsoc
