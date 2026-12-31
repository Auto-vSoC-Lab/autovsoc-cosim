#include "memory/qemu_ram_backend.h"

#include <algorithm>

namespace autovsoc {

QemuRamBackend::QemuRamBackend(SecureMemory *backend, uint64_t base,
                               uint64_t size, uint32_t chunk_size,
                               uint64_t backend_limit)
    : backend_(backend),
      base_(base),
      size_(size),
      chunk_size_(chunk_size ? chunk_size : kDefaultChunk),
      backend_limit_(backend_limit ? backend_limit : kBackendLimit)
{
}

MemoryResult QemuRamBackend::read(const MemoryRequest &request)
{
    return transfer(request, false);
}

MemoryResult QemuRamBackend::write(const MemoryRequest &request)
{
    return transfer(request, true);
}

MemoryResult QemuRamBackend::transfer(const MemoryRequest &request,
                                      bool is_write)
{
    MemoryResult result;
    if (request.length == 0) {
        return result;
    }
    if (request.data == nullptr) {
        result.error = MemoryError::NullBuffer;
        return result;
    }
    if (backend_ == nullptr) {
        result.error = MemoryError::BackendError;
        return result;
    }
    if (!memory_range_within(request.address, request.length, base_, size_)) {
        result.error = MemoryError::AddressError;
        return result;
    }
    // Segment/backend preflight (Option B): reject the whole presented
    // segment before any chunk if it would overflow, cross the 4 GiB/backend
    // capability limit, or leave the configured backend range. No bytes/side
    // effects are committed for this rejected segment.
    if (request.address >= backend_limit_) {
        result.error = MemoryError::AddressError;
        return result;
    }
    const uint64_t addr_off = request.address - base_;
    if (size_ - addr_off < request.length) {
        result.error = MemoryError::AddressError;
        return result;
    }
    if (request.address > UINT64_MAX - request.length ||
        request.length > backend_limit_ - request.address) {
        result.error = MemoryError::AddressError;
        return result;
    }

    uint64_t off = request.address;
    size_t remaining = request.length;
    uint8_t *p = request.data;
    while (remaining != 0) {
        const size_t n = std::min<size_t>(
            remaining, static_cast<size_t>(chunk_size_));
        if (off >= backend_limit_ ||
            static_cast<uint64_t>(n) > backend_limit_ - off) {
            result.error = MemoryError::AddressError;
            return result;
        }
        const bool ok = is_write
            ? backend_->write(static_cast<uint32_t>(off), p, n)
            : backend_->read(static_cast<uint32_t>(off), p, n);
        if (!ok) {
            result.error = MemoryError::BackendError;
            return result;
        }
        p += n;
        off += n;
        remaining -= n;
        result.bytes_completed += n;
        result.chunks_completed += 1;
    }
    return result;
}

} // namespace autovsoc
