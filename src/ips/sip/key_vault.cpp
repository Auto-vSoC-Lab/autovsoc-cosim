#include "ips/sip/key_vault.h"

#include <cstring>
#include <openssl/crypto.h>

namespace autovsoc {

bool KeyVault::load(unsigned slot, const uint8_t *key, size_t len)
{
    if (slot >= kSlots || key == nullptr || len == 0 || len > kMaxKey) {
        return false;
    }
    OPENSSL_cleanse(keys_[slot], kMaxKey);
    memcpy(keys_[slot], key, len);
    len_[slot] = len;
    valid_[slot] = true;
    return true;
}

bool KeyVault::get(unsigned slot, uint8_t *out, size_t *len_out) const
{
    if (slot >= kSlots || !valid_[slot] || out == nullptr) {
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
    OPENSSL_cleanse(keys_, sizeof(keys_));
    OPENSSL_cleanse(len_, sizeof(len_));
    OPENSSL_cleanse(valid_, sizeof(valid_));
}

} // namespace autovsoc
