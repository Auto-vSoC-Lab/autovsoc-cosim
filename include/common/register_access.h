#pragma once

#include <cstdint>
#include <cstddef>

namespace autovsoc {

enum class RegisterAccess {
    RO,
    WO,
    WO_R,      // write-only trigger with a retained readable value (e.g. SIP COMMAND)
    RW,
    W1C,
    Reserved
};

struct RegisterDesc {
    uint32_t offset;
    const char *name;
    uint32_t reset_value;
    RegisterAccess access;
    uint32_t writable_mask;
    bool side_effect;
};

inline const RegisterDesc *find_register(const RegisterDesc *table,
                                         size_t count, uint32_t offset)
{
    if (!table) {
        return nullptr;
    }
    for (size_t i = 0; i < count; i++) {
        if (table[i].offset == offset) {
            return &table[i];
        }
    }
    return nullptr;
}

inline uint32_t masked_write(uint32_t old_value, uint32_t value, uint32_t mask)
{
    return (old_value & ~mask) | (value & mask);
}

inline uint32_t w1c_apply(uint32_t status, uint32_t value)
{
    return status & ~value;
}

// Reserved offsets read 0 and ignore writes unless an IP documents otherwise.
inline uint32_t reserved_read()
{
    return 0;
}

} // namespace autovsoc
