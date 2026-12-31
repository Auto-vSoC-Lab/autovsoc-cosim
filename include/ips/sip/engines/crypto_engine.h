#pragma once
#include <cstdint>
#include <cstddef>

namespace autovsoc {

// Thin wrappers over vetted OpenSSL primitives. No cryptographic primitive
// is implemented from scratch here (spec §10.3).
class CryptoEngine {
public:
    static bool sha256(const uint8_t *msg, size_t len, uint8_t out[32]);
    static bool hmac_sha256(const uint8_t *key, size_t klen,
                            const uint8_t *msg, size_t len, uint8_t out[32]);
    static bool aes_ctr(const uint8_t *key, size_t klen, const uint8_t iv[16],
                        const uint8_t *in, uint8_t *out, size_t len);
    static bool aes_cmac(const uint8_t *key, size_t klen,
                         const uint8_t *msg, size_t len, uint8_t out[16]);
    static bool ecdsa_p256_verify(const uint8_t pub64[64],
                                  const uint8_t digest[32],
                                  const uint8_t sig64[64]);
    static bool random_bytes(uint8_t *buf, size_t len);
    static bool ecdsa_supported();
};

} // namespace autovsoc
