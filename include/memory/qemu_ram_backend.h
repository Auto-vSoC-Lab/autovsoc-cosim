#pragma once

#include <cstdint>

#include "common/secure_mem.h"
#include "memory/memory_target.h"

namespace autovsoc {

// MemoryTarget adapter over the legacy SecureMemory path (RemoteMemory or a
// MasterSecureMemory view). The backend itself is 32-bit/4 GiB-limited; this
// adapter validates each segment before issuing any chunk and counts only
// fully completed chunks.
class QemuRamBackend : public MemoryTarget {
public:
    static constexpr uint32_t kDefaultChunk = 4096;
    static constexpr uint64_t kBackendLimit = 1ULL << 32;

    QemuRamBackend(SecureMemory *backend, uint64_t base, uint64_t size,
                   uint32_t chunk_size = kDefaultChunk,
                   uint64_t backend_limit = kBackendLimit);

    const char *name() const override { return "qemu_ram_backend"; }
    MemoryResult read(const MemoryRequest &request) override;
    MemoryResult write(const MemoryRequest &request) override;

    uint64_t base() const { return base_; }
    uint64_t size() const { return size_; }

private:
    MemoryResult transfer(const MemoryRequest &request, bool is_write);

    SecureMemory *backend_;
    uint64_t base_;
    uint64_t size_;
    uint32_t chunk_size_;
    uint64_t backend_limit_;
};

} // namespace autovsoc
