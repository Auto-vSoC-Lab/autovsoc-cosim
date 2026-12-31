#include "memory/sparse_memory.h"

#include <algorithm>
#include <cstring>

namespace autovsoc {

namespace {
bool is_power_of_two(uint32_t v)
{
    return v != 0 && (v & (v - 1)) == 0;
}
} // namespace

SparseMemory::SparseMemory(uint64_t base, uint64_t size, uint32_t page_size,
                           uint64_t max_allocated_bytes)
    : base_(base),
      size_(size),
      page_size_(page_size ? page_size : kDefaultPageSize),
      max_allocated_bytes_(max_allocated_bytes)
{
    if (!is_power_of_two(page_size_) ||
        base > UINT64_MAX - size ||
        max_allocated_bytes_ > size_) {
        valid_ = false;
    }
}

void SparseMemory::reset()
{
    pages_.clear();
    allocated_bytes_ = 0;
}

MemoryResult SparseMemory::read(const MemoryRequest &request)
{
    return transfer(request, false);
}

MemoryResult SparseMemory::write(const MemoryRequest &request)
{
    return transfer(request, true);
}

MemoryResult SparseMemory::transfer(const MemoryRequest &request, bool is_write)
{
    MemoryResult result;
    if (!valid_) {
        result.error = MemoryError::AddressError;
        return result;
    }
    if (request.length == 0) {
        return result;
    }
    if (request.data == nullptr) {
        result.error = MemoryError::NullBuffer;
        return result;
    }
    if (!memory_range_within(request.address, request.length, base_, size_)) {
        result.error = MemoryError::AddressError;
        return result;
    }
    if (is_write && read_only_) {
        result.error = MemoryError::ReadOnly;
        return result;
    }
    if (request.access == MemoryAccessType::Execute && !executable_) {
        result.error = MemoryError::Unsupported;
        return result;
    }

    uint64_t offset = request.address - base_;
    size_t remaining = request.length;
    uint8_t *p = request.data;
    while (remaining != 0) {
        const uint64_t page_index = offset / page_size_;
        const uint32_t page_off = static_cast<uint32_t>(offset % page_size_);
        const size_t chunk = std::min<size_t>(
            remaining, static_cast<size_t>(page_size_ - page_off));
        auto it = pages_.find(page_index);
        if (!is_write) {
            if (it == pages_.end()) {
                std::memset(p, 0, chunk);
            } else {
                std::memcpy(p, it->second.data() + page_off, chunk);
            }
        } else {
            if (it == pages_.end()) {
                if (max_allocated_bytes_ != 0 &&
                    allocated_bytes_ > max_allocated_bytes_ - page_size_) {
                    result.error = MemoryError::LimitExceeded;
                    return result;
                }
                it = pages_.emplace(page_index,
                                    std::vector<uint8_t>(page_size_, 0)).first;
                allocated_bytes_ += page_size_;
            }
            std::memcpy(it->second.data() + page_off, p, chunk);
        }
        p += chunk;
        offset += chunk;
        remaining -= chunk;
        result.bytes_completed += chunk;
        result.chunks_completed += 1;
    }
    return result;
}

} // namespace autovsoc
