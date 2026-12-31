#pragma once

#include <cstdint>
#include <cstddef>

namespace autovsoc {

// SIP SHA-256 engine wrapper. Backends only compute; SIP owns scheduling,
// DMA, timing, status and IRQ.
class ShaHardwareEngine {
public:
    bool compute(const uint8_t *msg, size_t len, uint8_t out[32]) const;
};

} // namespace autovsoc
