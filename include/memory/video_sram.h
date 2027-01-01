#pragma once

#include <cstdint>
#include <map>

#include "common/secure_mem.h"

namespace autovsoc {

// Bounded video SRAM pool/buffer allocator (Phase 6). Buffers are 4 KiB
// aligned, deterministic IDs, no silent overwrite; read/write only within an
// allocated buffer. Also acts as the SecureMemory backing for video IPs.
class VideoSramPool : public SecureMemory {
public:
    static constexpr uint64_t kDefaultBase = 0x20000000ULL;
    static constexpr uint32_t kDefaultSize = 1u << 20; // 1 MiB
    static constexpr uint32_t kAlignment = 4096;
    static constexpr uint32_t kDefaultMaxBuffers = 32;

    enum class Error {
        Ok,
        InvalidSize,
        OutOfMemory,
        TooManyBuffers,
        InvalidId,
    };

    VideoSramPool(uint64_t base = kDefaultBase,
                  uint32_t size = kDefaultSize,
                  uint32_t max_buffers = kDefaultMaxBuffers);

    Error allocate(uint32_t bytes, uint32_t *id_out = nullptr,
                   uint64_t *addr_out = nullptr);
    Error release(uint32_t id);
    bool resolve(uint32_t id, uint64_t &addr, uint32_t &size) const;
    bool contains_allocated(uint64_t addr, size_t len) const;

    uint64_t base() const { return base_; }
    uint32_t allocated_bytes() const { return allocated_bytes_; }
    uint32_t used_buffers() const { return static_cast<uint32_t>(blocks_.size()); }
    uint32_t capacity() const { return size_; }
    uint32_t max_buffers() const { return max_buffers_; }
    void reset();

    // SecureMemory: only allocated ranges are readable/writable.
    bool read(uint32_t addr, void *buf, size_t len) override;
    bool write(uint32_t addr, const void *buf, size_t len) override;

private:
    struct Block {
        uint32_t offset = 0;
        uint32_t size = 0;
    };

    uint64_t base_;
    uint32_t size_;
    uint32_t max_buffers_;
    uint32_t allocated_bytes_ = 0;
    uint32_t next_id_ = 1;
    std::map<uint32_t, Block> blocks_;
    std::vector<uint8_t> storage_;
};

} // namespace autovsoc
