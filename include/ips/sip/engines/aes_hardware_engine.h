#pragma once

#include <cstdint>
#include <cstddef>

namespace autovsoc {

class AesHardwareEngine {
public:
    bool ctr(const uint8_t *key, size_t klen, const uint8_t iv[16],
             const uint8_t *in, uint8_t *out, size_t len) const;
    bool cmac(const uint8_t *key, size_t klen, const uint8_t *msg, size_t len,
              uint8_t out[16]) const;
};

} // namespace autovsoc
