#pragma once

#include <cstdint>
#include <map>
#include <vector>

#include "memory/memory_target.h"

namespace autovsoc {

// Paged sparse byte-addressable memory target. Pages are allocated lazily on
// first write; reads of unwritten pages return zero.
class SparseMemory : public MemoryTarget {
public:
    static constexpr uint32_t kDefaultPageSize = 4096;

    SparseMemory(uint64_t base, uint64_t size,
                 uint32_t page_size = kDefaultPageSize,
                 uint64_t max_allocated_bytes = 0);

    const char *name() const override { return "sparse_memory"; }
    MemoryResult read(const MemoryRequest &request) override;
    MemoryResult write(const MemoryRequest &request) override;

    void set_read_only(bool read_only) { read_only_ = read_only; }
    void set_executable(bool executable) { executable_ = executable; }
    bool read_only() const { return read_only_; }
    bool executable() const { return executable_; }
    void reset();
    uint64_t allocated_bytes() const { return allocated_bytes_; }
    uint64_t base() const { return base_; }
    uint64_t size() const { return size_; }

private:
    MemoryResult transfer(const MemoryRequest &request, bool is_write);

    uint64_t base_;
    uint64_t size_;
    uint32_t page_size_;
    uint64_t max_allocated_bytes_;
    uint64_t allocated_bytes_ = 0;
    bool read_only_ = false;
    bool executable_ = true;
    bool valid_ = true;
    std::map<uint64_t, std::vector<uint8_t>> pages_;
};

} // namespace autovsoc
