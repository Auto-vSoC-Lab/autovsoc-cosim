#include "ips/sip/engines/hmac_hardware_engine.h"

#include "ips/sip/engines/crypto_engine.h"

namespace autovsoc {

bool HmacHardwareEngine::hmac(const uint8_t *key, size_t klen,
                              const uint8_t *msg, size_t len,
                              uint8_t out[32]) const
{
    return CryptoEngine::hmac_sha256(key, klen, msg, len, out);
}

} // namespace autovsoc
