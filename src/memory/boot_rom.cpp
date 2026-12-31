#include "memory/boot_rom.h"

namespace autovsoc {

BootRomTarget::BootRomTarget(uint64_t base, uint64_t size,
                             SecureMemory *backing)
    : base_(base), size_(size), backing_(backing)
{
}

MemoryResult BootRomTarget::read(const MemoryRequest &request)
{
    MemoryResult result;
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
    if (request.address >= (1ULL << 32) ||
        request.length > (1ULL << 32) - request.address) {
        result.error = MemoryError::AddressError;
        return result;
    }
    if (backing_ == nullptr) {
        result.error = MemoryError::BackendError;
        return result;
    }
    if (!backing_->read(static_cast<uint32_t>(request.address), request.data,
                        request.length)) {
        result.error = MemoryError::BackendError;
        return result;
    }
    result.bytes_completed = request.length;
    result.chunks_completed = 1;
    return result;
}

MemoryResult BootRomTarget::write(const MemoryRequest &)
{
    MemoryResult result;
    result.error = MemoryError::ReadOnly;
    return result;
}

} // namespace autovsoc
