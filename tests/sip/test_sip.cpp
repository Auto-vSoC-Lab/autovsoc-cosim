#include <systemc>
#include <openssl/bn.h>
#include <openssl/ec.h>
#include <openssl/ecdsa.h>
#include <openssl/evp.h>
#include <unistd.h>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "common/secure_mem.h"
#include "ips/sip/engines/crypto_engine.h"
#include "ips/sip/sip_ip.h"
#include "devices/bootctrl_module.h"
#include "common/trace.h"

using namespace autovsoc;

static int failures = 0;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__,     \
                         #cond);                                             \
            failures++;                                                      \
        }                                                                    \
    } while (0)

#define CHECK_EQ(actual, expected)                                           \
    do {                                                                     \
        unsigned long long _a = (unsigned long long)(actual);                \
        unsigned long long _e = (unsigned long long)(expected);              \
        if (_a != _e) {                                                      \
            std::fprintf(stderr, "FAIL %s:%d: %s = 0x%llx, expected 0x%llx\n", \
                         __FILE__, __LINE__, #actual, _a, _e);               \
            failures++;                                                      \
        }                                                                    \
    } while (0)

struct SelectFailMemory : SimpleMemory {
    uint32_t fail_read_lo = 0, fail_read_hi = 0;
    uint32_t fail_write_lo = 0, fail_write_hi = 0;
    bool read_fail_enabled = false;
    bool write_fail_enabled = false;

    SelectFailMemory(uint32_t base, size_t size) : SimpleMemory(base, size)
    {
    }

    bool read(uint32_t addr, void *buf, size_t len) override
    {
        if (read_fail_enabled && addr >= fail_read_lo &&
            addr < fail_read_hi) {
            return false;
        }
        return SimpleMemory::read(addr, buf, len);
    }

    bool write(uint32_t addr, const void *buf, size_t len) override
    {
        if (write_fail_enabled && addr >= fail_write_lo &&
            addr < fail_write_hi) {
            return false;
        }
        return SimpleMemory::write(addr, buf, len);
    }
};

static const uint8_t sha_abc[32] = {
    0xba, 0x78, 0x16, 0xbf, 0x8f, 0x01, 0xcf, 0xea,
    0x41, 0x41, 0x40, 0xde, 0x5d, 0xae, 0x22, 0x23,
    0xb0, 0x03, 0x61, 0xa3, 0x96, 0x17, 0x7a, 0x9c,
    0xb4, 0x10, 0xff, 0x61, 0xf2, 0x00, 0x15, 0xad,
};
static const uint8_t hmac_4231_1[32] = {
    0xb0, 0x34, 0x4c, 0x61, 0xd8, 0xdb, 0x38, 0x53,
    0x5c, 0xa8, 0xaf, 0xce, 0xaf, 0x0b, 0xf1, 0x2b,
    0x88, 0x1d, 0xc2, 0x00, 0xc9, 0x83, 0x3d, 0xa7,
    0x26, 0xe9, 0x37, 0x6c, 0x2e, 0x32, 0xcf, 0xf7,
};
static const uint8_t aes_key[16] = {
    0x2b, 0x7e, 0x15, 0x16, 0x28, 0xae, 0xd2, 0xa6,
    0xab, 0xf7, 0x15, 0x88, 0x09, 0xcf, 0x4f, 0x3c,
};
static const uint8_t aes_iv[16] = {
    0xf0, 0xf1, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7,
    0xf8, 0xf9, 0xfa, 0xfb, 0xfc, 0xfd, 0xfe, 0xff,
};
static const uint8_t aes_pt[16] = {
    0x6b, 0xc1, 0xbe, 0xe2, 0x2e, 0x40, 0x9f, 0x96,
    0xe9, 0x3d, 0x7e, 0x11, 0x73, 0x93, 0x17, 0x2a,
};
static const uint8_t aes_ct[16] = {
    0x87, 0x4d, 0x61, 0x91, 0xb6, 0x20, 0xe3, 0x26,
    0x1b, 0xef, 0x68, 0x64, 0x99, 0x0d, 0xb6, 0xce,
};
static const uint8_t cmac_tag[16] = {
    0x07, 0x0a, 0x16, 0xb4, 0x6b, 0x4d, 0x41, 0x44,
    0xf7, 0x9b, 0xdd, 0x9d, 0xd0, 0x4a, 0x28, 0x7c,
};

static void make_ecdsa_vector(uint8_t pub64[64], const uint8_t digest[32],
                              uint8_t sig64[64])
{
    EC_KEY *ec = EC_KEY_new_by_curve_name(NID_X9_62_prime256v1);
    uint8_t buf[65];
    size_t len;
    ECDSA_SIG *sig;
    const BIGNUM *r, *s;

    CHECK(ec != nullptr);
    CHECK(EC_KEY_generate_key(ec) == 1);
    len = EC_POINT_point2oct(EC_KEY_get0_group(ec),
                             EC_KEY_get0_public_key(ec),
                             POINT_CONVERSION_UNCOMPRESSED, buf, sizeof(buf),
                             nullptr);
    CHECK_EQ(len, 65);
    std::memcpy(pub64, buf + 1, 64);
    sig = ECDSA_do_sign(digest, 32, ec);
    CHECK(sig != nullptr);
    ECDSA_SIG_get0(sig, &r, &s);
    CHECK_EQ(BN_bn2binpad(r, sig64, 32), 32);
    CHECK_EQ(BN_bn2binpad(s, sig64 + 32, 32), 32);
    ECDSA_SIG_free(sig);
    EC_KEY_free(ec);
}

static uint32_t hsm_cmd(HsmModule &hsm, uint32_t src, uint32_t dst,
                        uint32_t len, uint32_t slot, uint32_t cmd)
{
    hsm.write_reg(0x14, src);
    hsm.write_reg(0x18, dst);
    hsm.write_reg(0x1c, len);
    hsm.write_reg(0x20, slot);
    hsm.write_reg(0x10, cmd);
    return hsm.read_reg(0x28);
}

static void test_kats(HsmModule &hsm, SimpleMemory &mem)
{
    const uint32_t scratch = 0x80020000u;
    uint8_t got[64];

    CHECK_EQ(hsm.read_reg(0x00), 0x00010000u);
    CHECK_EQ(hsm.read_reg(0x04), 0x3fu);
    CHECK_EQ(hsm.read_reg(0x04) & AUTOVSOC_SEC_CAP_ECDSA_P256,
             AUTOVSOC_SEC_CAP_ECDSA_P256);

    /* SHA-256("abc") */
    CHECK(mem.write(scratch, (const uint8_t *)"abc", 3));
    CHECK_EQ(hsm_cmd(hsm, scratch, scratch + 0x100, 3, 0,
                     AUTOVSOC_SEC_HSM_CMD_SHA256),
             AUTOVSOC_SEC_RES_OK);
    CHECK(hsm.irq_status() & 1u);
    CHECK(mem.read(scratch + 0x100, got, 32));
    CHECK(std::memcmp(got, sha_abc, 32) == 0);
    hsm.write_reg(0x34, 7);

    /* bad lengths */
    CHECK_EQ(hsm_cmd(hsm, scratch, scratch + 0x100, 0, 0,
                     AUTOVSOC_SEC_HSM_CMD_SHA256),
             AUTOVSOC_SEC_RES_BAD_LEN);
    CHECK_EQ(hsm_cmd(hsm, scratch, scratch + 0x100, 4097, 0,
                     AUTOVSOC_SEC_HSM_CMD_SHA256),
             AUTOVSOC_SEC_RES_BAD_LEN);
    hsm.write_reg(0x34, 7);

    /* HMAC with 20-byte key slot 1 */
    uint8_t key20[20];
    std::memset(key20, 0x0b, sizeof(key20));
    CHECK(mem.write(scratch, key20, sizeof(key20)));
    CHECK_EQ(hsm_cmd(hsm, scratch, 0, 20, 1,
                     AUTOVSOC_SEC_HSM_CMD_LOAD_KEY),
             AUTOVSOC_SEC_RES_OK);
    hsm.write_reg(0x34, 7);
    CHECK(mem.write(scratch, (const uint8_t *)"Hi There", 8));
    CHECK_EQ(hsm_cmd(hsm, scratch, scratch + 0x100, 8, 1,
                     AUTOVSOC_SEC_HSM_CMD_HMAC_SHA256),
             AUTOVSOC_SEC_RES_OK);
    CHECK(mem.read(scratch + 0x100, got, 32));
    CHECK(std::memcmp(got, hmac_4231_1, 32) == 0);
    hsm.write_reg(0x34, 7);
    CHECK_EQ(hsm_cmd(hsm, scratch, scratch + 0x100, 8, 5,
                     AUTOVSOC_SEC_HSM_CMD_HMAC_SHA256),
             AUTOVSOC_SEC_RES_BAD_SLOT);
    hsm.write_reg(0x34, 7);

    /* AES-128-CTR enc/dec, IV at src + len */
    CHECK(mem.write(scratch, aes_key, 16));
    CHECK_EQ(hsm_cmd(hsm, scratch, 0, 16, 2,
                     AUTOVSOC_SEC_HSM_CMD_LOAD_KEY),
             AUTOVSOC_SEC_RES_OK);
    hsm.write_reg(0x34, 7);
    CHECK(mem.write(scratch, aes_pt, 16));
    CHECK(mem.write(scratch + 16, aes_iv, 16));
    CHECK_EQ(hsm_cmd(hsm, scratch, scratch + 0x100, 16, 2,
                     AUTOVSOC_SEC_HSM_CMD_AES_CTR_ENC),
             AUTOVSOC_SEC_RES_OK);
    CHECK(mem.read(scratch + 0x100, got, 16));
    CHECK(std::memcmp(got, aes_ct, 16) == 0);
    hsm.write_reg(0x34, 7);

    CHECK(mem.write(scratch + 0x200, aes_ct, 16));
    CHECK(mem.write(scratch + 0x210, aes_iv, 16));
    CHECK_EQ(hsm_cmd(hsm, scratch + 0x200, scratch + 0x300, 16, 2,
                     AUTOVSOC_SEC_HSM_CMD_AES_CTR_DEC),
             AUTOVSOC_SEC_RES_OK);
    CHECK(mem.read(scratch + 0x300, got, 16));
    CHECK(std::memcmp(got, aes_pt, 16) == 0);
    hsm.write_reg(0x34, 7);

    /* wrong key length (20-byte key slot 1) */
    CHECK_EQ(hsm_cmd(hsm, scratch, scratch + 0x100, 16, 1,
                     AUTOVSOC_SEC_HSM_CMD_AES_CTR_ENC),
             AUTOVSOC_SEC_RES_BAD_LEN);
    hsm.write_reg(0x34, 7);

    /* AES-256-CTR roundtrip */
    uint8_t key32[32];
    for (int i = 0; i < 32; i++) {
        key32[i] = static_cast<uint8_t>(0x40 + i);
    }
    CHECK(mem.write(scratch, key32, 32));
    CHECK_EQ(hsm_cmd(hsm, scratch, 0, 32, 3,
                     AUTOVSOC_SEC_HSM_CMD_LOAD_KEY),
             AUTOVSOC_SEC_RES_OK);
    hsm.write_reg(0x34, 7);
    CHECK(mem.write(scratch, aes_pt, 16));
    CHECK(mem.write(scratch + 16, aes_iv, 16));
    CHECK_EQ(hsm_cmd(hsm, scratch, scratch + 0x100, 16, 3,
                     AUTOVSOC_SEC_HSM_CMD_AES_CTR_ENC),
             AUTOVSOC_SEC_RES_OK);
    uint8_t ct256[16] = {};
    CHECK(mem.read(scratch + 0x100, ct256, 16));
    CHECK(mem.write(scratch + 0x200, ct256, 16));
    CHECK(mem.write(scratch + 0x210, aes_iv, 16));
    CHECK_EQ(hsm_cmd(hsm, scratch + 0x200, scratch + 0x300, 16, 3,
                     AUTOVSOC_SEC_HSM_CMD_AES_CTR_DEC),
             AUTOVSOC_SEC_RES_OK);
    CHECK(mem.read(scratch + 0x300, got, 16));
    CHECK(std::memcmp(got, aes_pt, 16) == 0);
    hsm.write_reg(0x34, 7);

    /* AES IV range overflow: src + len + 16 > 2^32 */
    CHECK_EQ(hsm_cmd(hsm, 0xfffffff0u, scratch + 0x100, 16, 2,
                     AUTOVSOC_SEC_HSM_CMD_AES_CTR_ENC),
             AUTOVSOC_SEC_RES_CRYPTO);
    hsm.write_reg(0x34, 7);

    /* AES-CMAC known-answer */
    CHECK(mem.write(scratch, aes_pt, 16));
    CHECK_EQ(hsm_cmd(hsm, scratch, scratch + 0x100, 16, 2,
                     AUTOVSOC_SEC_HSM_CMD_AES_CMAC),
             AUTOVSOC_SEC_RES_OK);
    CHECK(mem.read(scratch + 0x100, got, 16));
    CHECK(std::memcmp(got, cmac_tag, 16) == 0);
    hsm.write_reg(0x34, 7);

    /* AES-CMAC zero-length: source memory is not read. */
    {
        uint8_t expected_cmac0[16];
        uint8_t dummy = 0;
        CHECK(CryptoEngine::aes_cmac(aes_key, 16, &dummy, 0, expected_cmac0));
        CHECK_EQ(hsm_cmd(hsm, 0xffffffffu, scratch + 0x100, 0, 2,
                         AUTOVSOC_SEC_HSM_CMD_AES_CMAC),
                 AUTOVSOC_SEC_RES_OK);
        CHECK(mem.read(scratch + 0x100, got, 16));
        CHECK(std::memcmp(got, expected_cmac0, 16) == 0);
        hsm.write_reg(0x34, 7);
    }

    /* ECDSA P-256 verify */
    {
        uint8_t pub[64], sig[64], buf96[96];
        make_ecdsa_vector(pub, sha_abc, sig);
        CHECK(mem.write(scratch, pub, 64));
        CHECK_EQ(hsm_cmd(hsm, scratch, 0, 64, 4,
                         AUTOVSOC_SEC_HSM_CMD_LOAD_KEY),
                 AUTOVSOC_SEC_RES_OK);
        hsm.write_reg(0x34, 7);
        std::memcpy(buf96, sha_abc, 32);
        std::memcpy(buf96 + 32, sig, 64);
        CHECK(mem.write(scratch + 0x400, buf96, 96));
        CHECK_EQ(hsm_cmd(hsm, scratch + 0x400, 0, 96, 4,
                         AUTOVSOC_SEC_HSM_CMD_ECDSA_P256_VERIFY),
                 AUTOVSOC_SEC_RES_OK);
        hsm.write_reg(0x34, 7);
        buf96[0] ^= 1;
        CHECK(mem.write(scratch + 0x400, buf96, 96));
        CHECK_EQ(hsm_cmd(hsm, scratch + 0x400, 0, 96, 4,
                         AUTOVSOC_SEC_HSM_CMD_ECDSA_P256_VERIFY),
                 AUTOVSOC_SEC_RES_VERIFY);
        hsm.write_reg(0x34, 7);
        CHECK_EQ(hsm_cmd(hsm, scratch + 0x400, 0, 95, 4,
                         AUTOVSOC_SEC_HSM_CMD_ECDSA_P256_VERIFY),
                 AUTOVSOC_SEC_RES_BAD_LEN);
        CHECK_EQ(hsm_cmd(hsm, scratch + 0x400, 0, 96, 15,
                         AUTOVSOC_SEC_HSM_CMD_ECDSA_P256_VERIFY),
                 AUTOVSOC_SEC_RES_BAD_SLOT);
        hsm.write_reg(0x34, 7);
    }

    /* LOAD_KEY invalid slot/length; unknown command */
    CHECK_EQ(hsm_cmd(hsm, scratch, 0, 4, 16,
                     AUTOVSOC_SEC_HSM_CMD_LOAD_KEY),
             AUTOVSOC_SEC_RES_BAD_SLOT);
    CHECK_EQ(hsm_cmd(hsm, scratch, 0, 0, 0,
                     AUTOVSOC_SEC_HSM_CMD_LOAD_KEY),
             AUTOVSOC_SEC_RES_BAD_LEN);
    CHECK_EQ(hsm_cmd(hsm, scratch, 0, 65, 0,
                     AUTOVSOC_SEC_HSM_CMD_LOAD_KEY),
             AUTOVSOC_SEC_RES_BAD_LEN);
    CHECK_EQ(hsm_cmd(hsm, scratch, 0, 4, 0, 99),
             AUTOVSOC_SEC_RES_BAD_CMD);
    hsm.write_reg(0x34, 7);
}

static void test_dma_failures(HsmModule &hsm, SelectFailMemory &mem)
{
    const uint32_t scratch = 0x80020000u;
    uint8_t key16[16] = {};
    CHECK(mem.write(scratch, key16, sizeof(key16)));
    CHECK_EQ(hsm_cmd(hsm, scratch, 0, 16, 0,
                     AUTOVSOC_SEC_HSM_CMD_LOAD_KEY),
             AUTOVSOC_SEC_RES_OK);
    hsm.write_reg(0x34, 7);

    mem.read_fail_enabled = true;
    mem.fail_read_lo = scratch;
    mem.fail_read_hi = scratch + 0x100;
    CHECK_EQ(hsm_cmd(hsm, scratch, scratch + 0x200, 3, 0,
                     AUTOVSOC_SEC_HSM_CMD_SHA256),
             AUTOVSOC_SEC_RES_CRYPTO);
    CHECK_EQ(hsm_cmd(hsm, scratch, 0, 4, 9,
                     AUTOVSOC_SEC_HSM_CMD_LOAD_KEY),
             AUTOVSOC_SEC_RES_CRYPTO);
    mem.read_fail_enabled = false;
    hsm.write_reg(0x34, 7);

    mem.write_fail_enabled = true;
    mem.fail_write_lo = scratch + 0x200;
    mem.fail_write_hi = scratch + 0x300;
    CHECK_EQ(hsm_cmd(hsm, scratch, scratch + 0x200, 3, 0,
                     AUTOVSOC_SEC_HSM_CMD_SHA256),
             AUTOVSOC_SEC_RES_CRYPTO);
    mem.write_fail_enabled = false;
    hsm.write_reg(0x34, 7);
}

static void test_irq_semantics(HsmModule &hsm, SimpleMemory &mem)
{
    const uint32_t scratch = 0x80020000u;
    hsm.reset();

    /* error result (bad command) latches error bit only */
    hsm.write_reg(0x30, 2);
    hsm.write_reg(0x10, 99);
    CHECK_EQ(hsm.read_reg(0x28), AUTOVSOC_SEC_RES_BAD_CMD);
    CHECK_EQ(hsm.read_reg(0x2c), 2u);
    CHECK(hsm.irq_err());
    CHECK(!hsm.irq_done());
    CHECK(hsm.irq());
    hsm.write_reg(0x34, 2);
    CHECK_EQ(hsm.read_reg(0x2c), 0u);
    CHECK(!hsm.irq());

    /* IRQ latch retention: prior DONE + later ERROR coexist */
    hsm.write_reg(0x30, 3);
    CHECK(mem.write(scratch, (const uint8_t *)"abc", 3));
    hsm.write_reg(0x14, scratch);
    hsm.write_reg(0x18, scratch + 0x100);
    hsm.write_reg(0x1c, 3);
    hsm.write_reg(0x10, AUTOVSOC_SEC_HSM_CMD_SHA256);
    CHECK_EQ(hsm.read_reg(0x28), AUTOVSOC_SEC_RES_OK);
    CHECK_EQ(hsm.read_reg(0x2c), 1u);
    hsm.write_reg(0x10, 99);
    CHECK_EQ(hsm.read_reg(0x28), AUTOVSOC_SEC_RES_BAD_CMD);
    CHECK_EQ(hsm.read_reg(0x2c), 3u);
    CHECK(hsm.irq_done());
    CHECK(hsm.irq_err());
    hsm.write_reg(0x34, 7);
    CHECK_EQ(hsm.read_reg(0x2c), 0u);

    /* alert */
    hsm.write_reg(0x30, 4);
    hsm.write_reg(0x08, 2);
    CHECK_EQ(hsm.read_reg(0x38), 1u);
    CHECK_EQ(hsm.read_reg(0x2c), 4u);
    CHECK(hsm.irq_alert());
    hsm.write_reg(0x34, 4);
    CHECK_EQ(hsm.read_reg(0x38), 0u);
    CHECK_EQ(hsm.read_reg(0x2c), 0u);
    hsm.write_reg(0x30, 0);
}

static void test_busy_and_reset(HsmModule &timed, SimpleMemory &mem,
                                const TimingParams &tp)
{
    const uint32_t scratch = 0x80020000u;
    uint8_t key32[32];
    for (int i = 0; i < 32; i++) {
        key32[i] = static_cast<uint8_t>(0x10 + i);
    }
    timed.reset();
    timed.set_profile(SimProfile::Functional);
    CHECK(mem.write(scratch, key32, sizeof(key32)));
    CHECK_EQ(hsm_cmd(timed, scratch, 0, 32, 0,
                     AUTOVSOC_SEC_HSM_CMD_LOAD_KEY),
             AUTOVSOC_SEC_RES_OK);
    timed.write_reg(0x34, 7);

    /* hmac_boot works after completion (state Done) */
    {
        uint8_t out[32];
        CHECK(timed.hmac_boot(0, key32, 4, out));
    }

    /* switch to timed profile for a SHA-256 job */
    timed.set_profile(SimProfile::Timed);
    timed.set_timing(&tp);
    timed.write_reg(0x30, 1);
    timed.write_reg(0x14, scratch);
    timed.write_reg(0x18, scratch + 0x100);
    timed.write_reg(0x1c, 3);
    CHECK(mem.write(scratch, (const uint8_t *)"abc", 3));

    sc_core::sc_time t0 = sc_core::sc_time_stamp();
    sc_core::sc_time irq_time;
    bool irq_seen = false;
    timed.on_irq_change = [&]() {
        if (timed.irq() && !irq_seen) {
            irq_seen = true;
            irq_time = sc_core::sc_time_stamp();
        }
    };

    timed.write_reg(0x10, AUTOVSOC_SEC_HSM_CMD_SHA256);
    CHECK_EQ(timed.read_reg(0x0c), 1u); /* busy bit */
    CHECK(timed.state() == IpJobState::Busy);
    CHECK_EQ(timed.read_reg(0x2c), 0u);
    CHECK(!timed.irq());

    /* second command while busy: rejected, context unchanged */
    timed.write_reg(0x10, AUTOVSOC_SEC_HSM_CMD_AES_CTR_ENC);
    CHECK_EQ(timed.read_reg(0x0c), 1u);
    CHECK(timed.state() == IpJobState::Busy);

    /* hmac_boot unavailable while a command is in flight */
    {
        uint8_t out[32];
        CHECK(!timed.hmac_boot(0, key32, 4, out));
    }

    sc_core::sc_start(1, sc_core::SC_US);
    CHECK(timed.state() == IpJobState::Done);
    CHECK_EQ(timed.read_reg(0x0c), 0u);
    CHECK_EQ(timed.read_reg(0x28), AUTOVSOC_SEC_RES_OK);
    CHECK_EQ(timed.read_reg(0x2c), 1u);
    CHECK(timed.irq());
    CHECK(irq_seen);
    const double expected_ns = tp.setup_ns + tp.dma_fixed_ns +
                               tp.dma_fixed_ns + tp.completion_ns;
    sc_core::sc_time expected(static_cast<double>(expected_ns),
                              sc_core::SC_NS);
    CHECK((irq_time - t0) == expected);
    CHECK(timed.last_job_time() == expected);
    uint8_t got[32];
    CHECK(mem.read(scratch + 0x100, got, 32));
    CHECK(std::memcmp(got, sha_abc, 32) == 0);

    {
        uint8_t out[32];
        CHECK(timed.hmac_boot(0, key32, 4, out));
    }
    timed.on_irq_change = nullptr;

    /* reset during a timed job: no stale completion/publication */
    timed.reset();
    timed.set_profile(SimProfile::Timed);
    timed.set_timing(&tp);
    timed.write_reg(0x14, scratch);
    timed.write_reg(0x18, scratch + 0x100);
    timed.write_reg(0x1c, 3);
    timed.write_reg(0x10, AUTOVSOC_SEC_HSM_CMD_SHA256);
    CHECK(timed.state() == IpJobState::Busy);
    sc_core::sc_start(50, sc_core::SC_NS);
    timed.reset();
    sc_core::sc_start(1, sc_core::SC_US);
    CHECK(timed.state() == IpJobState::Idle);
    CHECK_EQ(timed.read_reg(0x0c), 0u);
    CHECK_EQ(timed.read_reg(0x28), 0u);
    CHECK_EQ(timed.read_reg(0x2c), 0u);
    CHECK(!timed.irq());
}

static void test_reset_zeroization(HsmModule &hsm, SimpleMemory &mem)
{
    const uint32_t scratch = 0x80020000u;
    hsm.reset();
    uint8_t k[16];
    std::memset(k, 0x5a, sizeof(k));
    CHECK(mem.write(scratch, k, sizeof(k)));
    CHECK_EQ(hsm_cmd(hsm, scratch, 0, 16, 5,
                     AUTOVSOC_SEC_HSM_CMD_LOAD_KEY),
             AUTOVSOC_SEC_RES_OK);
    hsm.write_reg(0x08, 2);
    CHECK_EQ(hsm.read_reg(0x38), 1u);
    hsm.reset();
    CHECK_EQ(hsm.read_reg(0x38), 0u);
    CHECK_EQ(hsm.read_reg(0x2c), 0u);
    CHECK_EQ(hsm.read_reg(0x28), 0u);
    CHECK(mem.write(scratch, (const uint8_t *)"abc", 3));
    CHECK_EQ(hsm_cmd(hsm, scratch, scratch + 0x100, 3, 5,
                     AUTOVSOC_SEC_HSM_CMD_HMAC_SHA256),
             AUTOVSOC_SEC_RES_BAD_SLOT);
    uint8_t out[32];
    CHECK(!hsm.hmac_boot(5, k, 4, out));
}

static void test_trace_no_key_bytes(HsmModule &hsm, SimpleMemory &mem)
{
    const uint32_t scratch = 0x80020000u;
    uint8_t key[16];
    for (int i = 0; i < 16; i++) {
        key[i] = static_cast<uint8_t>(0xb0 + i);
    }
    hsm.reset();
    CHECK(mem.write(scratch, key, sizeof(key)));

    TraceSink trace(true);
    hsm.set_trace(&trace);
    CHECK_EQ(hsm_cmd(hsm, scratch, 0, 16, 7,
                     AUTOVSOC_SEC_HSM_CMD_LOAD_KEY),
             AUTOVSOC_SEC_RES_OK);
    hsm.set_trace(nullptr);

    /* Capture stderr around a traced command. */
    std::fflush(stderr);
    int saved_fd = dup(2);
    FILE *tmp = std::tmpfile();
    CHECK(tmp != nullptr);
    if (tmp) {
        dup2(fileno(tmp), 2);
        hsm.set_trace(&trace);
        CHECK_EQ(hsm_cmd(hsm, scratch, 0, 16, 7,
                         AUTOVSOC_SEC_HSM_CMD_LOAD_KEY),
                 AUTOVSOC_SEC_RES_OK);
        hsm.set_trace(nullptr);
        std::fflush(stderr);
        dup2(saved_fd, 2);
        close(saved_fd);
        std::rewind(tmp);
        std::string captured;
        char buf[512];
        size_t n;
        while ((n = std::fread(buf, 1, sizeof(buf), tmp)) > 0) {
            captured.append(buf, n);
        }
        std::fclose(tmp);
        CHECK(captured.find("JOB_ACCEPTED") != std::string::npos);
        const std::string key_str(reinterpret_cast<const char *>(key),
                                  sizeof(key));
        CHECK(captured.find(key_str) == std::string::npos);
    } else {
        close(saved_fd);
    }
    hsm.write_reg(0x34, 7);
    hsm.reset();
}

static void test_timed_commit_and_reset(HsmModule &timed, SimpleMemory &mem,
                                        const TimingParams &tp2)
{
    const uint32_t scratch = 0x80020000u;
    CHECK(mem.write(scratch, (const uint8_t *)"abc", 3));
    uint8_t sentinel[32];
    std::memset(sentinel, 0xa5, sizeof(sentinel));

    /* Case A: reset during modeled DMA-write latency -> no output commit. */
    timed.reset();
    timed.set_profile(SimProfile::Timed);
    timed.set_timing(&tp2);
    timed.write_reg(0x30, 1);
    CHECK(mem.write(scratch + 0x100, sentinel, sizeof(sentinel)));
    timed.write_reg(0x14, scratch);
    timed.write_reg(0x18, scratch + 0x100);
    timed.write_reg(0x1c, 3);
    timed.write_reg(0x10, AUTOVSOC_SEC_HSM_CMD_SHA256);
    CHECK(timed.state() == IpJobState::Busy);
    sc_core::sc_start(15, sc_core::SC_NS);
    uint8_t during[32];
    CHECK(mem.read(scratch + 0x100, during, sizeof(during)));
    CHECK(std::memcmp(during, sentinel, sizeof(sentinel)) == 0);
    timed.reset();
    sc_core::sc_start(1, sc_core::SC_US);
    CHECK(timed.state() == IpJobState::Idle);
    CHECK_EQ(timed.read_reg(0x0c), 0u);
    CHECK_EQ(timed.read_reg(0x28), 0u);
    CHECK_EQ(timed.read_reg(0x2c), 0u);
    CHECK(!timed.irq());
    uint8_t after[32];
    CHECK(mem.read(scratch + 0x100, after, sizeof(after)));
    CHECK(std::memcmp(after, sentinel, sizeof(sentinel)) == 0);

    /* Case B: reset during completion wait after output commit -> output
       remains (no rollback) but DONE/IRQ is not published. */
    timed.reset();
    timed.set_profile(SimProfile::Timed);
    timed.set_timing(&tp2);
    timed.write_reg(0x30, 1);
    CHECK(mem.write(scratch + 0x100, sentinel, sizeof(sentinel)));
    timed.write_reg(0x14, scratch);
    timed.write_reg(0x18, scratch + 0x100);
    timed.write_reg(0x1c, 3);
    timed.write_reg(0x10, AUTOVSOC_SEC_HSM_CMD_SHA256);
    sc_core::sc_start(28, sc_core::SC_NS);
    timed.reset();
    sc_core::sc_start(1, sc_core::SC_US);
    CHECK(timed.state() == IpJobState::Idle);
    CHECK_EQ(timed.read_reg(0x0c), 0u);
    CHECK_EQ(timed.read_reg(0x28), 0u);
    CHECK_EQ(timed.read_reg(0x2c), 0u);
    CHECK(!timed.irq());
    CHECK(mem.read(scratch + 0x100, after, sizeof(after)));
    CHECK(std::memcmp(after, sha_abc, 32) == 0);

    /* Case C: reset during modeled DMA-read latency -> no output commit. */
    timed.reset();
    timed.set_profile(SimProfile::Timed);
    timed.set_timing(&tp2);
    timed.write_reg(0x30, 1);
    CHECK(mem.write(scratch + 0x100, sentinel, sizeof(sentinel)));
    timed.write_reg(0x14, scratch);
    timed.write_reg(0x18, scratch + 0x100);
    timed.write_reg(0x1c, 3);
    timed.write_reg(0x10, AUTOVSOC_SEC_HSM_CMD_SHA256);
    sc_core::sc_start(5, sc_core::SC_NS);
    timed.reset();
    sc_core::sc_start(1, sc_core::SC_US);
    CHECK(timed.state() == IpJobState::Idle);
    CHECK_EQ(timed.read_reg(0x0c), 0u);
    CHECK_EQ(timed.read_reg(0x28), 0u);
    CHECK_EQ(timed.read_reg(0x2c), 0u);
    CHECK(!timed.irq());
    CHECK(mem.read(scratch + 0x100, after, sizeof(after)));
    CHECK(std::memcmp(after, sentinel, sizeof(sentinel)) == 0);

    /* Case D: reset during modeled processing latency -> no output commit. */
    timed.reset();
    timed.set_profile(SimProfile::Timed);
    timed.set_timing(&tp2);
    timed.write_reg(0x30, 1);
    CHECK(mem.write(scratch + 0x100, sentinel, sizeof(sentinel)));
    timed.write_reg(0x14, scratch);
    timed.write_reg(0x18, scratch + 0x100);
    timed.write_reg(0x1c, 3);
    timed.write_reg(0x10, AUTOVSOC_SEC_HSM_CMD_SHA256);
    sc_core::sc_start(11, sc_core::SC_NS);
    timed.reset();
    sc_core::sc_start(1, sc_core::SC_US);
    CHECK(timed.state() == IpJobState::Idle);
    CHECK_EQ(timed.read_reg(0x0c), 0u);
    CHECK_EQ(timed.read_reg(0x28), 0u);
    CHECK_EQ(timed.read_reg(0x2c), 0u);
    CHECK(!timed.irq());
    CHECK(mem.read(scratch + 0x100, after, sizeof(after)));
    CHECK(std::memcmp(after, sentinel, sizeof(sentinel)) == 0);

    /* Case E: reset during LOAD_KEY read latency cancels the pending vault
       update (slot remains invalid after reset). */
    uint8_t keya[16];
    std::memset(keya, 0x33, sizeof(keya));
    timed.reset();
    timed.set_profile(SimProfile::Timed);
    timed.set_timing(&tp2);
    CHECK(mem.write(scratch, keya, sizeof(keya)));
    timed.write_reg(0x14, scratch);
    timed.write_reg(0x1c, 16);
    timed.write_reg(0x20, 2);
    timed.write_reg(0x10, AUTOVSOC_SEC_HSM_CMD_LOAD_KEY);
    sc_core::sc_start(5, sc_core::SC_NS);
    timed.reset();
    sc_core::sc_start(1, sc_core::SC_US);
    CHECK(timed.state() == IpJobState::Idle);
    uint8_t mac[32];
    CHECK(!timed.hmac_boot(2, (const uint8_t *)"abc", 3, mac));
    timed.set_profile(SimProfile::Functional);
    timed.write_reg(0x14, scratch);
    timed.write_reg(0x18, scratch + 0x100);
    timed.write_reg(0x1c, 3);
    timed.write_reg(0x20, 2);
    timed.write_reg(0x10, AUTOVSOC_SEC_HSM_CMD_HMAC_SHA256);
    CHECK_EQ(timed.read_reg(0x28), AUTOVSOC_SEC_RES_BAD_SLOT);
}

static void test_dma_read_mutation_timing(HsmModule &timed, SimpleMemory &mem,
                                          const TimingParams &tp2)
{
    const uint32_t scratch = 0x80020000u;
    const uint32_t msg_addr = scratch + 0x100;
    const uint32_t dst_addr = scratch + 0x200;

    /* SHA-256 source is read after the modeled DMA-read latency; mutating
       the source during that latency changes the computed digest. */
    uint8_t xyz_digest[32];
    CHECK(CryptoEngine::sha256((const uint8_t *)"xyz", 3, xyz_digest));
    CHECK(mem.write(scratch, (const uint8_t *)"abc", 3));
    uint8_t sentinel[32];
    std::memset(sentinel, 0xa5, sizeof(sentinel));
    CHECK(mem.write(dst_addr, sentinel, sizeof(sentinel)));

    timed.reset();
    timed.set_profile(SimProfile::Timed);
    timed.set_timing(&tp2);
    timed.write_reg(0x30, 1);
    timed.write_reg(0x14, scratch);
    timed.write_reg(0x18, dst_addr);
    timed.write_reg(0x1c, 3);
    timed.write_reg(0x10, AUTOVSOC_SEC_HSM_CMD_SHA256);
    sc_core::sc_start(5, sc_core::SC_NS);
    CHECK(mem.write(scratch, (const uint8_t *)"xyz", 3));
    sc_core::sc_start(1, sc_core::SC_US);
    CHECK(timed.state() == IpJobState::Done);
    CHECK_EQ(timed.read_reg(0x28), AUTOVSOC_SEC_RES_OK);
    uint8_t got[32];
    CHECK(mem.read(dst_addr, got, sizeof(got)));
    CHECK(std::memcmp(got, xyz_digest, 32) == 0);

    /* LOAD_KEY reads the key after the modeled read latency; mutating the
       key source during the latency loads the new key bytes. */
    uint8_t key_a[16], key_b[16];
    std::memset(key_a, 0x11, sizeof(key_a));
    std::memset(key_b, 0x22, sizeof(key_b));
    uint8_t expected_mac[32];
    CHECK(CryptoEngine::hmac_sha256(key_b, sizeof(key_b),
                                    (const uint8_t *)"abc", 3, expected_mac));
    CHECK(mem.write(scratch, key_a, sizeof(key_a)));
    CHECK(mem.write(msg_addr, (const uint8_t *)"abc", 3));

    timed.reset();
    timed.set_profile(SimProfile::Timed);
    timed.set_timing(&tp2);
    timed.write_reg(0x14, scratch);
    timed.write_reg(0x1c, 16);
    timed.write_reg(0x20, 1);
    timed.write_reg(0x10, AUTOVSOC_SEC_HSM_CMD_LOAD_KEY);
    sc_core::sc_start(5, sc_core::SC_NS);
    CHECK(mem.write(scratch, key_b, sizeof(key_b)));
    sc_core::sc_start(1, sc_core::SC_US);
    CHECK(timed.state() == IpJobState::Done);
    CHECK_EQ(timed.read_reg(0x28), AUTOVSOC_SEC_RES_OK);

    timed.set_profile(SimProfile::Functional);
    timed.write_reg(0x14, msg_addr);
    timed.write_reg(0x18, dst_addr);
    timed.write_reg(0x1c, 3);
    timed.write_reg(0x20, 1);
    timed.write_reg(0x10, AUTOVSOC_SEC_HSM_CMD_HMAC_SHA256);
    CHECK_EQ(timed.read_reg(0x28), AUTOVSOC_SEC_RES_OK);
    CHECK(mem.read(dst_addr, got, sizeof(got)));
    CHECK(std::memcmp(got, expected_mac, 32) == 0);
}

static void test_timed_command_latencies(HsmModule &timed, SimpleMemory &mem,
                                         const TimingParams &tp3)
{
    const uint32_t scratch = 0x80020000u;
    const uint32_t buf96_addr = scratch + 0x400;
    const uint32_t out_addr = scratch + 0x500;
    const uint8_t msg[3] = {'a', 'b', 'c'};
    uint8_t key16[16];
    for (int i = 0; i < 16; i++) {
        key16[i] = static_cast<uint8_t>(0x60 + i);
    }
    CHECK(mem.write(scratch + 0x300, key16, sizeof(key16)));

    /* Prepare keys while functional so the vault is populated before timed
       command latency checks. */
    timed.reset();
    timed.set_profile(SimProfile::Functional);
    uint8_t pub[64], sig[64], buf96[96];
    make_ecdsa_vector(pub, sha_abc, sig);
    CHECK(mem.write(scratch, pub, sizeof(pub)));
    CHECK_EQ(hsm_cmd(timed, scratch, 0, 64, 4,
                     AUTOVSOC_SEC_HSM_CMD_LOAD_KEY),
             AUTOVSOC_SEC_RES_OK);
    CHECK(mem.write(scratch, aes_key, sizeof(aes_key)));
    CHECK_EQ(hsm_cmd(timed, scratch, 0, 16, 2,
                     AUTOVSOC_SEC_HSM_CMD_LOAD_KEY),
             AUTOVSOC_SEC_RES_OK);
    timed.write_reg(0x34, 7);

    timed.set_profile(SimProfile::Timed);
    timed.set_timing(&tp3);
    sc_core::sc_time irq_time;
    bool irq_seen = false;
    timed.on_irq_change = [&]() {
        if (timed.irq() && !irq_seen) {
            irq_seen = true;
            irq_time = sc_core::sc_time_stamp();
        }
    };

    /* ECDSA verify valid: setup + read(96) + processing(96) + completion;
       no DMA-write overhead because there is no output DMA transaction. */
    std::memcpy(buf96, sha_abc, 32);
    std::memcpy(buf96 + 32, sig, 64);
    CHECK(mem.write(buf96_addr, buf96, sizeof(buf96)));
    timed.write_reg(0x30, 3);
    irq_seen = false;
    sc_core::sc_time t0 = sc_core::sc_time_stamp();
    timed.write_reg(0x14, buf96_addr);
    timed.write_reg(0x18, out_addr);
    timed.write_reg(0x1c, 96);
    timed.write_reg(0x20, 4);
    timed.write_reg(0x10, AUTOVSOC_SEC_HSM_CMD_ECDSA_P256_VERIFY);
    sc_core::sc_start(1, sc_core::SC_US);
    CHECK(timed.state() == IpJobState::Done);
    CHECK_EQ(timed.read_reg(0x28), AUTOVSOC_SEC_RES_OK);
    CHECK(irq_seen);
    const sc_core::sc_time ecdsa_expected(116, sc_core::SC_NS);
    CHECK((irq_time - t0) == ecdsa_expected);
    CHECK(timed.last_job_time() == ecdsa_expected);

    /* ECDSA verify invalid: VERIFY is a valid executed processing result, so
       the same processing latency applies; only the result differs. */
    timed.write_reg(0x34, 7);
    buf96[0] ^= 1;
    CHECK(mem.write(buf96_addr, buf96, sizeof(buf96)));
    irq_seen = false;
    t0 = sc_core::sc_time_stamp();
    timed.write_reg(0x14, buf96_addr);
    timed.write_reg(0x18, out_addr);
    timed.write_reg(0x1c, 96);
    timed.write_reg(0x20, 4);
    timed.write_reg(0x10, AUTOVSOC_SEC_HSM_CMD_ECDSA_P256_VERIFY);
    sc_core::sc_start(1, sc_core::SC_US);
    CHECK(timed.state() == IpJobState::Error);
    CHECK_EQ(timed.read_reg(0x28), AUTOVSOC_SEC_RES_VERIFY);
    CHECK(irq_seen);
    CHECK((irq_time - t0) == ecdsa_expected);
    CHECK(timed.last_job_time() == ecdsa_expected);

    /* Zero-length AES-CMAC: no source DMA read => no DMA-read fixed
       overhead; only 16-byte tag write + completion are modeled. */
    timed.write_reg(0x34, 7);
    uint8_t expected_cmac0[16];
    uint8_t dummy = 0;
    CHECK(CryptoEngine::aes_cmac(aes_key, 16, &dummy, 0, expected_cmac0));
    irq_seen = false;
    t0 = sc_core::sc_time_stamp();
    timed.write_reg(0x14, 0xffffffffu);
    timed.write_reg(0x18, out_addr);
    timed.write_reg(0x1c, 0);
    timed.write_reg(0x20, 2);
    timed.write_reg(0x10, AUTOVSOC_SEC_HSM_CMD_AES_CMAC);
    sc_core::sc_start(1, sc_core::SC_US);
    CHECK(timed.state() == IpJobState::Done);
    CHECK_EQ(timed.read_reg(0x28), AUTOVSOC_SEC_RES_OK);
    CHECK(irq_seen);
    const sc_core::sc_time cmac0_expected(20, sc_core::SC_NS);
    CHECK((irq_time - t0) == cmac0_expected);
    uint8_t tag[16];
    CHECK(mem.read(out_addr, tag, sizeof(tag)));
    CHECK(std::memcmp(tag, expected_cmac0, sizeof(tag)) == 0);

    /* LOAD_KEY: DMA read(16) + processing(1) + key_vault_write_ns + completion;
       no DMA-write fixed overhead because no guest write transaction occurs. */
    timed.write_reg(0x34, 7);
    irq_seen = false;
    t0 = sc_core::sc_time_stamp();
    timed.write_reg(0x14, scratch + 0x300);
    timed.write_reg(0x1c, 16);
    timed.write_reg(0x20, 6);
    timed.write_reg(0x10, AUTOVSOC_SEC_HSM_CMD_LOAD_KEY);
    sc_core::sc_start(1, sc_core::SC_US);
    CHECK(timed.state() == IpJobState::Done);
    CHECK_EQ(timed.read_reg(0x28), AUTOVSOC_SEC_RES_OK);
    CHECK(irq_seen);
    const sc_core::sc_time load_expected(26, sc_core::SC_NS);
    CHECK((irq_time - t0) == load_expected);
    CHECK(timed.last_job_time() == load_expected);
    uint8_t mac_out[32];
    CHECK(timed.hmac_boot(6, msg, sizeof(msg), mac_out));
}

int sc_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    SimpleMemory mem(0x80000000u, 0x400000u);
    SelectFailMemory fail_mem(0x80000000u, 0x400000u);
    SimpleMemory timed_mem(0x80000000u, 0x400000u);

    TimingParams tp;
    tp.setup_ns = 100.0;
    tp.dma_fixed_ns = 10.0;
    tp.dma_bytes_per_sec = 0.0;
    tp.process_work_units_per_sec = 0.0;
    tp.completion_ns = 50.0;

    TimingParams tp2;
    tp2.setup_ns = 0.0;
    tp2.dma_fixed_ns = 10.0;
    tp2.dma_bytes_per_sec = 0.0;
    tp2.process_work_units_per_sec = 1e9;
    tp2.completion_ns = 10.0;

    TimingParams tp3 = tp2;
    tp3.key_vault_write_ns = 5.0;

    HsmModule hsm("hsm", &mem);
    HsmModule fail_hsm("fail_hsm", &fail_mem);
    HsmModule timed("timed_sip", &timed_mem, &tp);
    hsm.reset();
    fail_hsm.reset();
    timed.reset();
    timed.set_profile(SimProfile::Timed);
    timed.set_timing(&tp);

    sc_core::sc_start(sc_core::SC_ZERO_TIME);

    test_kats(hsm, mem);
    test_dma_failures(fail_hsm, fail_mem);
    test_irq_semantics(hsm, mem);
    test_reset_zeroization(hsm, mem);
    test_trace_no_key_bytes(hsm, mem);
    test_busy_and_reset(timed, timed_mem, tp);
    test_timed_commit_and_reset(timed, timed_mem, tp2);
    test_dma_read_mutation_timing(timed, timed_mem, tp2);
    test_timed_command_latencies(timed, timed_mem, tp3);

    if (failures == 0) {
        std::printf("ALL SIP TESTS PASSED\n");
        return 0;
    }
    std::fprintf(stderr, "%d test(s) FAILED\n", failures);
    return 1;
}
