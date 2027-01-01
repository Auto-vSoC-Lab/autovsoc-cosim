#pragma once

#include <cstdint>

namespace autovsoc {

// Single authoritative SystemC timestamp source (Phase 7). Derives from
// SystemC simulation time only; never host wall clock. Monotonic 64-bit ns.
class GlobalTimestamp {
public:
    GlobalTimestamp() = default;

    uint64_t now_ns() const;
    uint64_t capture();
    void set_compare(uint64_t value);
    uint64_t compare_value() const { return compare_; }
    bool compare_reached() const;
    bool poll_compare();
    std::uint64_t tick_count() const { return tick_count_; }
    void reset();

private:
    mutable uint64_t last_ns_ = 0;
    mutable uint64_t tick_count_ = 0;
    uint64_t compare_ = UINT64_MAX;
    bool compare_latched_ = false;
};

} // namespace autovsoc
