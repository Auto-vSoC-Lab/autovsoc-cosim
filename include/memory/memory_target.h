#pragma once

#include <cstddef>
#include <cstdint>

#include "common/soc_types.h"

namespace autovsoc {

enum class MemoryError {
    Ok,
    Unmapped,
    AddressError,
    NullBuffer,
    PermissionDenied,
    ReadOnly,
    LimitExceeded,
    Unsupported,
    BackendError
};

enum class MemoryAccessType { Read, Write, Execute };
enum class MemoryInitiator { Cpu, Dma };

struct MemoryAttributes {
    uint16_t logical_master_id = 0;
    uint16_t stream_id = 0;
    MemoryInitiator initiator = MemoryInitiator::Dma;
    SecurityState security = SecurityState::NonSecure;
    PrivilegeLevel privilege = PrivilegeLevel::Privileged;
};

struct MemoryRequest {
    uint64_t address = 0;
    uint8_t *data = nullptr;
    size_t length = 0;
    MemoryAccessType access = MemoryAccessType::Read;
    MemoryAttributes attributes;
};

struct MemoryResult {
    MemoryError error = MemoryError::Ok;
    uint64_t bytes_completed = 0;
    uint32_t chunks_completed = 0;
    double service_time_ns = 0.0;

    bool ok() const
    {
        return error == MemoryError::Ok;
    }
};

inline const char *memory_error_name(MemoryError error)
{
    switch (error) {
    case MemoryError::Ok: return "OK";
    case MemoryError::Unmapped: return "UNMAPPED";
    case MemoryError::AddressError: return "ADDRESS_ERROR";
    case MemoryError::NullBuffer: return "NULL_BUFFER";
    case MemoryError::PermissionDenied: return "PERMISSION_DENIED";
    case MemoryError::ReadOnly: return "READ_ONLY";
    case MemoryError::LimitExceeded: return "LIMIT_EXCEEDED";
    case MemoryError::Unsupported: return "UNSUPPORTED";
    case MemoryError::BackendError: return "BACKEND_ERROR";
    }
    return "UNKNOWN";
}

// Overflow-safe [addr, addr+len) check against a bounded target/region.
inline bool memory_range_within(uint64_t addr, size_t len, uint64_t base,
                                uint64_t size)
{
    if (addr < base) {
        return false;
    }
    const uint64_t off = addr - base;
    if (off > size) {
        return false;
    }
    return static_cast<uint64_t>(len) <= size - off;
}

class MemoryTarget {
public:
    virtual ~MemoryTarget() = default;
    virtual const char *name() const = 0;
    virtual MemoryResult read(const MemoryRequest &request) = 0;
    virtual MemoryResult write(const MemoryRequest &request) = 0;
};

} // namespace autovsoc
