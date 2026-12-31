#include "ips/sip/engines/crypto_engine.h"

#include <openssl/bn.h>
#include <openssl/cmac.h>
#include <openssl/ec.h>
#include <openssl/ecdsa.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>
#include <cstring>
#include <vector>

namespace autovsoc {

bool CryptoEngine::sha256(const uint8_t *msg, size_t len, uint8_t out[32])
{
    unsigned int outlen = 0;
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    bool ok = ctx &&
              EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr) == 1 &&
              EVP_DigestUpdate(ctx, msg, len) == 1 &&
              EVP_DigestFinal_ex(ctx, out, &outlen) == 1 &&
              outlen == 32;
    EVP_MD_CTX_free(ctx);
    return ok;
}

bool CryptoEngine::hmac_sha256(const uint8_t *key, size_t klen,
                               const uint8_t *msg, size_t len,
                               uint8_t out[32])
{
    unsigned int outlen = 0;

    return HMAC(EVP_sha256(), key, (int)klen, msg, len, out, &outlen) != nullptr &&
           outlen == 32;
}

bool CryptoEngine::aes_ctr(const uint8_t *key, size_t klen,
                           const uint8_t iv[16], const uint8_t *in,
                           uint8_t *out, size_t len)
{
    const EVP_CIPHER *cipher = nullptr;
    EVP_CIPHER_CTX *ctx;
    int outl = 0, total = 0;

    if (klen == 16) {
        cipher = EVP_aes_128_ctr();
    } else if (klen == 32) {
        cipher = EVP_aes_256_ctr();
    } else {
        return false;
    }
    ctx = EVP_CIPHER_CTX_new();
    if (!ctx) {
        return false;
    }
    bool ok = EVP_EncryptInit_ex(ctx, cipher, nullptr, key, iv) == 1 &&
              (len == 0 || EVP_EncryptUpdate(ctx, out, &outl, in, (int)len) == 1);
    total = outl;
    if (ok && len != 0) {
        int fin = 0;
        ok = EVP_EncryptFinal_ex(ctx, out + total, &fin) == 1;
        total += fin;
    }
    EVP_CIPHER_CTX_free(ctx);
    return ok && (size_t)total == len;
}

bool CryptoEngine::aes_cmac(const uint8_t *key, size_t klen,
                            const uint8_t *msg, size_t len, uint8_t out[16])
{
    const EVP_CIPHER *cipher = nullptr;
    CMAC_CTX *ctx;
    size_t outlen = 0;

    if (klen == 16) {
        cipher = EVP_aes_128_cbc();
    } else if (klen == 32) {
        cipher = EVP_aes_256_cbc();
    } else {
        return false;
    }
    ctx = CMAC_CTX_new();
    if (!ctx) {
        return false;
    }
    bool ok = CMAC_Init(ctx, key, klen, cipher, nullptr) == 1 &&
              CMAC_Update(ctx, msg, len) == 1 &&
              CMAC_Final(ctx, out, &outlen) == 1 && outlen == 16;
    CMAC_CTX_free(ctx);
    return ok;
}

bool CryptoEngine::ecdsa_p256_verify(const uint8_t pub64[64],
                                     const uint8_t digest[32],
                                     const uint8_t sig64[64])
{
    EC_GROUP *grp = EC_GROUP_new_by_curve_name(NID_X9_62_prime256v1);
    EC_POINT *pt = nullptr;
    EC_KEY *ec = nullptr;
    EVP_PKEY *pkey = nullptr;
    EVP_PKEY_CTX *pctx = nullptr;
    ECDSA_SIG *sig = nullptr;
    uint8_t pub65[65];
    uint8_t der[128];
    uint8_t *p = der;
    int derlen;
    bool ok = false;

    if (!grp) {
        return false;
    }
    pub65[0] = 0x04;
    memcpy(pub65 + 1, pub64, 64);
    pt = EC_POINT_new(grp);
    if (!pt || EC_POINT_oct2point(grp, pt, pub65, sizeof(pub65), nullptr) != 1) {
        goto out;
    }
    ec = EC_KEY_new();
    if (!ec || EC_KEY_set_group(ec, grp) != 1 ||
        EC_KEY_set_public_key(ec, pt) != 1) {
        goto out;
    }
    pkey = EVP_PKEY_new();
    if (!pkey || EVP_PKEY_assign_EC_KEY(pkey, ec) != 1) {
        goto out;
    }
    ec = nullptr; /* owned by pkey */

    sig = ECDSA_SIG_new();
    if (!sig || !ECDSA_SIG_set0(sig,
                                BN_bin2bn(sig64, 32, nullptr),
                                BN_bin2bn(sig64 + 32, 32, nullptr))) {
        goto out;
    }
    derlen = i2d_ECDSA_SIG(sig, &p);
    if (derlen <= 0) {
        goto out;
    }
    pctx = EVP_PKEY_CTX_new(pkey, nullptr);
    if (!pctx || EVP_PKEY_verify_init(pctx) != 1) {
        goto out;
    }
    ok = EVP_PKEY_verify(pctx, der, (size_t)derlen, digest, 32) == 1;

out:
    EVP_PKEY_CTX_free(pctx);
    ECDSA_SIG_free(sig);
    EVP_PKEY_free(pkey);
    EC_KEY_free(ec);
    EC_POINT_free(pt);
    EC_GROUP_free(grp);
    return ok;
}

bool CryptoEngine::random_bytes(uint8_t *buf, size_t len)
{
    return RAND_bytes(buf, (int)len) == 1;
}

bool CryptoEngine::ecdsa_supported()
{
    return true; /* OpenSSL EC backend is mandatory in this build */
}

} // namespace autovsoc
