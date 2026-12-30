#pragma once
#include <cstdint>
#include <cstddef>
#include <cstring>

namespace autovsoc {

// Internal key storage. Secret key bytes are never exposed through MMIO.
class KeyVault {
public:
    static constexpr unsigned kSlots = 16;
    static constexpr size_t kMaxKey = 64;

    bool load(unsigned slot, const uint8_t *key, size_t len);
    bool get(unsigned slot, uint8_t *out, size_t *len_out) const;
    bool valid(unsigned slot) const;
    size_t length(unsigned slot) const;
    void zeroize();

private:
    uint8_t keys_[kSlots][kMaxKey] = {};
    size_t len_[kSlots] = {};
    bool valid_[kSlots] = {};
};

} // namespace autovsoc
