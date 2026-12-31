#pragma once

#include <cstdint>
#include <vector>

#include "memory/memory_target.h"

namespace autovsoc {

// Bounded contiguous SRAM target for hardware-local or test regions.
class SramTarget : public MemoryTarget {
public:
    SramTarget(uint64_t base, uint64_t size, bool read_only = false,
               bool clear_on_reset = true);

    const char *name() const override { return "sram"; }
    MemoryResult read(const MemoryRequest &request) override;
    MemoryResult write(const MemoryRequest &request) override;

    void reset();
    uint64_t base() const { return base_; }
    uint64_t size() const { return size_; }
    bool read_only() const { return read_only_; }

private:
    MemoryResult transfer(const MemoryRequest &request, bool is_write);

    uint64_t base_;
    uint64_t size_;
    bool read_only_;
    bool clear_on_reset_;
    bool valid_ = true;
    std::vector<uint8_t> data_;
};

} // namespace autovsoc
