#include "ips/sip/engines/ecdsa_hardware_engine.h"

#include "ips/sip/engines/crypto_engine.h"

namespace autovsoc {

bool EcdsaHardwareEngine::supported() const
{
    return CryptoEngine::ecdsa_supported();
}

bool EcdsaHardwareEngine::verify(const uint8_t pub64[64],
                                 const uint8_t digest[32],
                                 const uint8_t sig64[64]) const
{
    return CryptoEngine::ecdsa_p256_verify(pub64, digest, sig64);
}

} // namespace autovsoc
