#pragma once

#include <cstdint>
#include <cstddef>

namespace autovsoc {

class HmacHardwareEngine {
public:
    bool hmac(const uint8_t *key, size_t klen, const uint8_t *msg,
              size_t len, uint8_t out[32]) const;
};

} // namespace autovsoc
