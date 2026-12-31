#include "memory/sram.h"

#include <cstring>

namespace autovsoc {

SramTarget::SramTarget(uint64_t base, uint64_t size, bool read_only,
                       bool clear_on_reset)
    : base_(base),
      size_(size),
      read_only_(read_only),
      clear_on_reset_(clear_on_reset)
{
    if (size == 0 || base > UINT64_MAX - size ||
        size > static_cast<uint64_t>(SIZE_MAX)) {
        valid_ = false;
        return;
    }
    data_.assign(static_cast<size_t>(size), 0);
}

void SramTarget::reset()
{
    if (clear_on_reset_) {
        for (uint8_t &b : data_) {
            b = 0;
        }
    }
}

MemoryResult SramTarget::read(const MemoryRequest &request)
{
    return transfer(request, false);
}

MemoryResult SramTarget::write(const MemoryRequest &request)
{
    return transfer(request, true);
}

MemoryResult SramTarget::transfer(const MemoryRequest &request, bool is_write)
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
    const size_t off = static_cast<size_t>(request.address - base_);
    if (is_write) {
        std::memcpy(data_.data() + off, request.data, request.length);
    } else {
        std::memcpy(request.data, data_.data() + off, request.length);
    }
    result.bytes_completed = request.length;
    result.chunks_completed = 1;
    return result;
}

} // namespace autovsoc
