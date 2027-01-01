#pragma once

#include "ips/safety/safety_sram.h"

namespace autovsoc {

// Reduced SCP SRAM (Phase 9): bounded 128 KiB default; QEMU SCP SRAM remains
// QEMU-owned until coordinated migration.
class ScpSram : public SafetySram {
public:
    static constexpr uint32_t kDefaultBytes = 128u * 1024u;
    explicit ScpSram(uint32_t bytes = kDefaultBytes) : SafetySram(bytes) {}
};

} // namespace autovsoc
