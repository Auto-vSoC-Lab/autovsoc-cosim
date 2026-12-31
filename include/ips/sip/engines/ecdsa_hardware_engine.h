#pragma once

#include <cstdint>

namespace autovsoc {

class EcdsaHardwareEngine {
public:
    bool supported() const;
    bool verify(const uint8_t pub64[64], const uint8_t digest[32],
                const uint8_t sig64[64]) const;
};

} // namespace autovsoc
