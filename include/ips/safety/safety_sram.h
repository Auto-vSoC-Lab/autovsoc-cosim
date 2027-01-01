#pragma once

#include <cstdint>
#include <vector>

namespace autovsoc {

// Reduced SAIL shared SRAM (Phase 9): bounded 256 KiB default, explicit
// bounds/error, clear on reset. QEMU safety SRAM remains QEMU-owned until a
// coordinated migration.
class SafetySram {
public:
    static constexpr uint32_t kDefaultBytes = 256u * 1024u;

    explicit SafetySram(uint32_t bytes = kDefaultBytes);

    uint32_t size() const { return static_cast<uint32_t>(bytes_.size()); }
    bool read(uint32_t addr, void *buf, size_t len) const;
    bool write(uint32_t addr, const void *buf, size_t len);
    void reset();
    bool retention_preserve() const { return retention_preserve_; }
    void set_retention_preserve(bool keep) { retention_preserve_ = keep; }

private:
    std::vector<uint8_t> bytes_;
    bool retention_preserve_ = false;
};

} // namespace autovsoc
