#pragma once

#include <cstdint>
#include <vector>

namespace autovsoc {

// Bounded local NPU SRAM (Phase 8). Model memory, not a hardware ABI.
class NpuSram {
public:
    explicit NpuSram(uint32_t size_bytes = 1u << 20);

    uint32_t size() const { return static_cast<uint32_t>(bytes_.size()); }
    bool write(uint32_t offset, const void *data, size_t len);
    bool read(uint32_t offset, void *data, size_t len) const;
    void clear();
    void reset() { clear(); }

private:
    std::vector<uint8_t> bytes_;
};

} // namespace autovsoc
