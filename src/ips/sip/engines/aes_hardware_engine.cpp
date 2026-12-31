#include "ips/sip/engines/aes_hardware_engine.h"

#include "ips/sip/engines/crypto_engine.h"

namespace autovsoc {

bool AesHardwareEngine::ctr(const uint8_t *key, size_t klen,
                            const uint8_t iv[16], const uint8_t *in,
                            uint8_t *out, size_t len) const
{
    return CryptoEngine::aes_ctr(key, klen, iv, in, out, len);
}

bool AesHardwareEngine::cmac(const uint8_t *key, size_t klen,
                             const uint8_t *msg, size_t len,
                             uint8_t out[16]) const
{
    return CryptoEngine::aes_cmac(key, klen, msg, len, out);
}

} // namespace autovsoc
