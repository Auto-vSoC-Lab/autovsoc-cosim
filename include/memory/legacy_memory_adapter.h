#pragma once

#include <cstdint>

#include "common/dma_channel.h"
#include "common/secure_mem.h"
#include "memory/memory_service.h"

namespace autovsoc {

inline DmaError to_dma_error(MemoryError error)
{
    switch (error) {
    case MemoryError::Ok: return DmaError::Ok;
    case MemoryError::NullBuffer: return DmaError::NullBuffer;
    case MemoryError::AddressError:
    case MemoryError::Unmapped:
    case MemoryError::PermissionDenied:
    case MemoryError::ReadOnly:
    case MemoryError::LimitExceeded:
        return DmaError::RangeError;
    case MemoryError::BackendError:
        return DmaError::BusError;
    case MemoryError::Unsupported:
        return DmaError::ConfigError;
    }
    return DmaError::BusError;
}

// Bridges the legacy 32-bit SecureMemory API to MemoryService without changing
// legacy IP behavior unless explicitly injected. Legacy paths keep using
// RemoteMemory/MasterSecureMemory by default.
class LegacyMemoryAdapter : public SecureMemory {
public:
    LegacyMemoryAdapter(MemoryService &service, MemoryAttributes attributes)
        : service_(service), attrs_(attributes)
    {
    }

    bool read(uint32_t addr, void *buf, size_t len) override
    {
        if (len == 0) {
            return true;
        }
        MemoryRequest req;
        req.address = addr;
        req.data = static_cast<uint8_t *>(buf);
        req.length = len;
        req.attributes = attrs_;
        MemoryResult r = service_.read(req);
        return r.error == MemoryError::Ok && r.bytes_completed == len;
    }

    bool write(uint32_t addr, const void *buf, size_t len) override
    {
        if (len == 0) {
            return true;
        }
        MemoryRequest req;
        req.address = addr;
        req.data = const_cast<uint8_t *>(static_cast<const uint8_t *>(buf));
        req.length = len;
        req.attributes = attrs_;
        MemoryResult r = service_.write(req);
        return r.error == MemoryError::Ok && r.bytes_completed == len;
    }

private:
    MemoryService &service_;
    MemoryAttributes attrs_;
};

} // namespace autovsoc
