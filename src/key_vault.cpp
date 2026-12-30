#include "key_vault.h"
#include <cstring>

namespace autovsoc {

bool KeyVault::load(unsigned slot, const uint8_t *key, size_t len)
{
    if (slot >= kSlots || len == 0 || len > kMaxKey) {
        return false;
    }
    memset(keys_[slot], 0, kMaxKey);
    memcpy(keys_[slot], key, len);
    len_[slot] = len;
    valid_[slot] = true;
    return true;
}

bool KeyVault::get(unsigned slot, uint8_t *out, size_t *len_out) const
{
    if (slot >= kSlots || !valid_[slot]) {
        return false;
    }
    memcpy(out, keys_[slot], len_[slot]);
    if (len_out) {
        *len_out = len_[slot];
    }
    return true;
}

bool KeyVault::valid(unsigned slot) const
{
    return slot < kSlots && valid_[slot];
}

size_t KeyVault::length(unsigned slot) const
{
    return slot < kSlots ? len_[slot] : 0;
}

void KeyVault::zeroize()
{
    memset(keys_, 0, sizeof(keys_));
    memset(len_, 0, sizeof(len_));
    memset(valid_, 0, sizeof(valid_));
}

} // namespace autovsoc
