#include "ips/sip/engines/sha_hardware_engine.h"

#include "ips/sip/engines/crypto_engine.h"

namespace autovsoc {

bool ShaHardwareEngine::compute(const uint8_t *msg, size_t len,
                                uint8_t out[32]) const
{
    return CryptoEngine::sha256(msg, len, out);
}

} // namespace autovsoc
