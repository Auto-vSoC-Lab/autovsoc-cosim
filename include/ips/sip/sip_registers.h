#pragma once

#include <cstdint>
#include <cstddef>

#include "common/register_access.h"

namespace autovsoc {

class SipRegisterBank {
public:
    // COMMAND (0x10) is represented as WO_R (write-only trigger with a
    // retained readable value) in the descriptor table; guest-visible
    // readback behavior is unchanged.
    static constexpr uint32_t kVersion = 0x00010000u;
    static constexpr uint32_t kIrqDone = 0;
    static constexpr uint32_t kIrqErr = 1;
    static constexpr uint32_t kIrqAlert = 2;

    static const RegisterDesc *descriptors(size_t &count);

    void reset();
    uint32_t read(uint32_t off) const;
    void write(uint32_t off, uint32_t val);

    uint32_t control = 0;
    uint32_t status = 0;
    uint32_t command = 0;
    uint32_t source_addr = 0;
    uint32_t dest_addr = 0;
    uint32_t length = 0;
    uint32_t key_slot = 0;
    uint32_t algorithm = 0;
    uint32_t result_status = 0;
};

} // namespace autovsoc
