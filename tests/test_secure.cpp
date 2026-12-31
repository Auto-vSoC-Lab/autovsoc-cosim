#include <systemc.h>
#include <openssl/bn.h>
#include <openssl/ec.h>
#include <openssl/ecdsa.h>
#include <openssl/evp.h>
#include <cstdio>
#include <cstring>
#include <vector>

#include "common/secure_mem.h"
#include "ips/sip/engines/crypto_engine.h"
#include "ips/sip/sip_ip.h"
#include "devices/trng_module.h"
#include "devices/secdebug_module.h"
#include "devices/bootctrl_module.h"
#include "bridge_tlm.h"

using namespace autovsoc;

static int failures = 0;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);  \
            failures++;                                                      \
        }                                                                    \
    } while (0)

#define CHECK_EQ(actual, expected)                                           \
    do {                                                                     \
        unsigned long long _a = (unsigned long long)(actual);                \
        unsigned long long _e = (unsigned long long)(expected);              \
        if (_a != _e) {                                                      \
            fprintf(stderr, "FAIL %s:%d: %s = 0x%llx, expected 0x%llx\n",    \
                    __FILE__, __LINE__, #actual, _a, _e);                    \
            failures++;                                                      \
        }                                                                    \
    } while (0)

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
    memcpy(pub64, buf + 1, 64);
    sig = ECDSA_do_sign(digest, 32, ec);
    CHECK(sig != nullptr);
    ECDSA_SIG_get0(sig, &r, &s);
    CHECK_EQ(BN_bn2binpad(r, sig64, 32), 32);
    CHECK_EQ(BN_bn2binpad(s, sig64 + 32, 32), 32);
    ECDSA_SIG_free(sig);
    EC_KEY_free(ec);
}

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
static const uint8_t boot_tag[32] = {
    0x6b, 0x1c, 0x95, 0x86, 0x68, 0xe3, 0x8d, 0x02,
    0xf8, 0x71, 0xa1, 0x65, 0xcb, 0xf7, 0x7d, 0x68,
    0x1f, 0x1b, 0xbc, 0xe2, 0xf0, 0xa1, 0x71, 0xdc,
    0xf1, 0xbd, 0x9e, 0xb0, 0xae, 0xb7, 0x6e, 0x54,
};

int sc_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    SimpleMemory mem(0x80000000u, 0x100000u);
    const uint32_t scratch = 0x80020000u;

    auto write_buf = [&](uint32_t addr, const uint8_t *b, size_t n) {
        CHECK(mem.write(addr, b, n));
    };
    auto read_buf = [&](uint32_t addr, uint8_t *b, size_t n) {
        CHECK(mem.read(addr, b, n));
    };

    HsmModule hsm("hsm", &mem);
    hsm.reset();
    auto hsm_cmd = [&](uint32_t src, uint32_t dst, uint32_t len, uint32_t slot,
                       uint32_t cmd) {
        hsm.write_reg(0x14, src);
        hsm.write_reg(0x18, dst);
        hsm.write_reg(0x1c, len);
        hsm.write_reg(0x20, slot);
        hsm.write_reg(0x10, cmd);
        return hsm.read_reg(0x28);
    };

    CHECK_EQ(hsm.read_reg(0x04), 0x3f);
    CHECK_EQ(hsm.read_reg(0x00), 0x00010000u);

    /* --- HSM KATs --- */
    {
        uint8_t key20[20];
        uint8_t got[32];

        memset(key20, 0x0b, sizeof(key20));
        write_buf(scratch, key20, sizeof(key20));
        CHECK_EQ(hsm_cmd(scratch, 0, 20, 1, AUTOVSOC_SEC_HSM_CMD_LOAD_KEY), 0);
        hsm.write_reg(0x34, 7);

        write_buf(scratch, (const uint8_t *)"abc", 3);
        CHECK_EQ(hsm_cmd(scratch, scratch + 0x100, 3, 0,
                         AUTOVSOC_SEC_HSM_CMD_SHA256), 0);
        CHECK(hsm.irq_status() & 1);
        read_buf(scratch + 0x100, got, 32);
        CHECK(memcmp(got, sha_abc, 32) == 0);
        hsm.write_reg(0x34, 7);

        write_buf(scratch, (const uint8_t *)"Hi There", 8);
        CHECK_EQ(hsm_cmd(scratch, scratch + 0x100, 8, 1,
                         AUTOVSOC_SEC_HSM_CMD_HMAC_SHA256), 0);
        read_buf(scratch + 0x100, got, 32);
        CHECK(memcmp(got, hmac_4231_1, 32) == 0);
        hsm.write_reg(0x34, 7);

        write_buf(scratch, aes_key, 16);
        CHECK_EQ(hsm_cmd(scratch, 0, 16, 2, AUTOVSOC_SEC_HSM_CMD_LOAD_KEY), 0);
        hsm.write_reg(0x34, 7);

        write_buf(scratch, aes_pt, 16);
        write_buf(scratch + 16, aes_iv, 16);
        CHECK_EQ(hsm_cmd(scratch, scratch + 0x100, 16, 2,
                         AUTOVSOC_SEC_HSM_CMD_AES_CTR_ENC), 0);
        read_buf(scratch + 0x100, got, 16);
        CHECK(memcmp(got, aes_ct, 16) == 0);
        hsm.write_reg(0x34, 7);

        write_buf(scratch + 0x200, aes_ct, 16);
        write_buf(scratch + 0x210, aes_iv, 16);
        CHECK_EQ(hsm_cmd(scratch + 0x200, scratch + 0x300, 16, 2,
                         AUTOVSOC_SEC_HSM_CMD_AES_CTR_DEC), 0);
        read_buf(scratch + 0x300, got, 16);
        CHECK(memcmp(got, aes_pt, 16) == 0);
        hsm.write_reg(0x34, 7);

        write_buf(scratch, aes_pt, 16);
        CHECK_EQ(hsm_cmd(scratch, scratch + 0x100, 16, 2,
                         AUTOVSOC_SEC_HSM_CMD_AES_CMAC), 0);
        read_buf(scratch + 0x100, got, 16);
        CHECK(memcmp(got, cmac_tag, 16) == 0);
        hsm.write_reg(0x34, 7);

        /* AES-CMAC zero-length: source memory must not be read. */
        {
            uint8_t expected_cmac0[16];
            uint8_t dummy = 0;

            CHECK(CryptoEngine::aes_cmac(aes_key, 16, &dummy, 0, expected_cmac0));
            CHECK_EQ(hsm_cmd(0xffffffffu, scratch + 0x100, 0, 2,
                             AUTOVSOC_SEC_HSM_CMD_AES_CMAC), 0);
            read_buf(scratch + 0x100, got, 16);
            CHECK(memcmp(got, expected_cmac0, 16) == 0);
            hsm.write_reg(0x34, 7);
        }

        /* AES-CTR IV address overflow: src + length + 16 exceeds 2^32. */
        CHECK_EQ(hsm_cmd(0xfffffff0u, scratch + 0x100, 16, 2,
                         AUTOVSOC_SEC_HSM_CMD_AES_CTR_ENC),
                 AUTOVSOC_SEC_RES_CRYPTO);
        hsm.write_reg(0x34, 7);

        /* ECDSA P-256 verify through OpenSSL */
        uint8_t pub[64], sig[64], buf96[96];

        make_ecdsa_vector(pub, sha_abc, sig);
        write_buf(scratch, pub, 64);
        CHECK_EQ(hsm_cmd(scratch, 0, 64, 3, AUTOVSOC_SEC_HSM_CMD_LOAD_KEY), 0);
        memcpy(buf96, sha_abc, 32);
        memcpy(buf96 + 32, sig, 64);
        write_buf(scratch + 0x400, buf96, 96);
        CHECK_EQ(hsm_cmd(scratch + 0x400, 0, 96, 3,
                         AUTOVSOC_SEC_HSM_CMD_ECDSA_P256_VERIFY), 0);
        buf96[0] ^= 1;
        write_buf(scratch + 0x400, buf96, 96);
        CHECK_EQ(hsm_cmd(scratch + 0x400, 0, 96, 3,
                         AUTOVSOC_SEC_HSM_CMD_ECDSA_P256_VERIFY), 5);
        CHECK_EQ(hsm_cmd(scratch + 0x400, 0, 96, 15,
                         AUTOVSOC_SEC_HSM_CMD_ECDSA_P256_VERIFY), 2);
        hsm.write_reg(0x34, 7);
    }

    /* --- Alert / IRQ --- */
    hsm.write_reg(0x30, 7);
    hsm.write_reg(0x08, 2);
    CHECK(hsm.irq_status() & 4);
    CHECK(hsm.security_event() & 1);
    CHECK(hsm.irq_alert());
    hsm.write_reg(0x34, 4);
    CHECK((hsm.irq_status() & 4) == 0);
    CHECK(!hsm.irq_alert());

    /* --- Reset clears volatile keys --- */
    hsm.reset();
    write_buf(scratch, (const uint8_t *)"A", 1);
    CHECK_EQ(hsm_cmd(scratch, scratch + 0x100, 1, 1,
                     AUTOVSOC_SEC_HSM_CMD_HMAC_SHA256), 2);

    /* --- TRNG --- */
    {
        TrngModule trng("trng");
        uint32_t v1, v2;

        trng.reset();
        CHECK_EQ(trng.read_reg(0x04), 2);
        CHECK_EQ(trng.read_reg(0x00), 0);
        trng.write_reg(0x08, 1);
        CHECK_EQ(trng.read_reg(0x04), 3);
        v1 = trng.read_reg(0x00);
        v2 = trng.read_reg(0x00);
        CHECK(v1 != v2);
        trng.reset();
        trng.write_reg(0x08, 1);
        CHECK_EQ(trng.read_reg(0x00), v1);
        CHECK_EQ(trng.read_reg(0x00), v2);
    }

    /* --- secdebug lifecycle --- */
    SecdebugModule sd("secdebug");
    CHECK_EQ(sd.read_reg(0x00), 0);
    sd.write_reg(0x08, 1);
    CHECK_EQ(sd.read_reg(0x0c), 1);
    sd.write_reg(0x04, 1);
    CHECK_EQ(sd.read_reg(0x00), 1);
    sd.write_reg(0x04, 2);
    CHECK_EQ(sd.read_reg(0x00), 2);
    CHECK_EQ(sd.read_reg(0x0c), 2);
    sd.write_reg(0x08, 1);
    CHECK_EQ(sd.read_reg(0x0c), 2);
    sd.write_reg(0x04, 3);
    CHECK_EQ(sd.read_reg(0x00), 3);
    CHECK_EQ(sd.read_reg(0x0c), 6);
    sd.write_reg(0x04, 2);
    CHECK_EQ(sd.read_reg(0x00), 3);
    sd.reset();
    CHECK_EQ(sd.read_reg(0x00), 3);

    /* --- secure boot controller --- */
    {
        uint8_t key32[32];
        SecdebugModule sd_ok("sd_ok");
        SimpleOtp otp;

        memset(key32, 0x42, sizeof(key32));
        write_buf(scratch, key32, sizeof(key32));
        CHECK_EQ(hsm_cmd(scratch, 0, 32, 0, AUTOVSOC_SEC_HSM_CMD_LOAD_KEY), 0);
        hsm.write_reg(0x34, 7);

        BootctrlModule bc("bc", &mem, &hsm, &sd_ok, &otp);
        const uint32_t img = 0x80020100;
        const char *img_str = "AUTOVSOC-IMAGE-V1";

        write_buf(img, (const uint8_t *)img_str, 17);
        write_buf(img + 17, boot_tag, 32);
        bc.write_reg(0x00, img);
        bc.write_reg(0x04, 17);
        bc.write_reg(0x18, 1);
        bc.write_reg(0x08, 1);
        CHECK_EQ(bc.result(), 0);
        CHECK_EQ(bc.release(), 7);
        CHECK_EQ(bc.read_reg(0x14), 1);
        CHECK_EQ(bc.read_reg(0x20), 0x1b1f5517);
        CHECK_EQ(bc.read_reg(0x24), 0x2691ba99);
        bc.write_reg(0x08, 1);
        CHECK_EQ(bc.result(), 2);
        CHECK_EQ(bc.release(), 0);
        CHECK(bc.irq());
        bc.write_reg(0x48, 1);
        CHECK(!bc.irq());
        bc.write_reg(0x18, 2);
        bc.write_reg(0x08, 1);
        CHECK_EQ(bc.result(), 0);
        CHECK_EQ(bc.read_reg(0x14), 2);

        /* Early failure clears the digest from the previous successful run. */
        bc.write_reg(0x04, 0);
        bc.write_reg(0x08, 1);
        CHECK_EQ(bc.result(), AUTOVSOC_BOOT_RESULT_BAD_ARG);
        CHECK_EQ(bc.read_reg(0x20), 0);
        CHECK_EQ(bc.read_reg(0x24), 0);
        bc.write_reg(0x04, 17);

        uint8_t bad[17];
        memcpy(bad, img_str, 17);
        bad[0] ^= 1;
        write_buf(0x80020200, bad, 17);
        write_buf(0x80020200 + 17, boot_tag, 32);
        bc.write_reg(0x00, 0x80020200);
        bc.write_reg(0x18, 3);
        bc.write_reg(0x08, 1);
        CHECK_EQ(bc.result(), 1);
        CHECK_EQ(bc.release(), 0);

        /* revoked key */
        SimpleOtp otp_rev;
        otp_rev.fuse[14] = 1;
        BootctrlModule bc_rev("bc_rev", &mem, &hsm, &sd_ok, &otp_rev);
        bc_rev.write_reg(0x00, img);
        bc_rev.write_reg(0x04, 17);
        bc_rev.write_reg(0x18, 1);
        bc_rev.write_reg(0x08, 1);
        CHECK_EQ(bc_rev.result(), 3);

        /* RMA lifecycle deny */
        SimpleOtp otp_rma;
        BootctrlModule bc_rma("bc_rma", &mem, &hsm, &sd, &otp_rma);
        bc_rma.write_reg(0x00, img);
        bc_rma.write_reg(0x04, 17);
        bc_rma.write_reg(0x18, 1);
        bc_rma.write_reg(0x08, 1);
        CHECK_EQ(bc_rma.result(), 4);
    }

    /* --- RegTlmBridge validation --- */
    {
        struct DummyReg {
            uint32_t v = 0;
            uint32_t read_reg(uint32_t) { return v; }
            void write_reg(uint32_t, uint32_t x) { v = x; }
        };
        DummyReg reg;
        RegTlmBridge<DummyReg> br("br", &reg, 0x1000, 0x100);
        uint8_t data[4] = {1, 2, 3, 4};
        sc_core::sc_time delay = sc_core::SC_ZERO_TIME;
        tlm::tlm_generic_payload trans;

        trans.set_data_ptr(data);
        trans.set_data_length(4);
        trans.set_streaming_width(4);
        trans.set_address(0x1000);
        trans.set_command(tlm::TLM_IGNORE_COMMAND);
        br.b_transport(trans, delay);
        CHECK_EQ(trans.get_response_status(), tlm::TLM_COMMAND_ERROR_RESPONSE);

        trans.set_command(tlm::TLM_WRITE_COMMAND);
        trans.set_byte_enable_ptr(data);
        trans.set_byte_enable_length(4);
        br.b_transport(trans, delay);
        CHECK_EQ(trans.get_response_status(), tlm::TLM_BYTE_ENABLE_ERROR_RESPONSE);
        trans.set_byte_enable_ptr(nullptr);
        trans.set_byte_enable_length(0);

        trans.set_streaming_width(8);
        br.b_transport(trans, delay);
        CHECK_EQ(trans.get_response_status(), tlm::TLM_BURST_ERROR_RESPONSE);
        trans.set_streaming_width(4);

        trans.set_address(0x1100);
        br.b_transport(trans, delay);
        CHECK_EQ(trans.get_response_status(), tlm::TLM_ADDRESS_ERROR_RESPONSE);
        trans.set_address(0x1000);
        trans.set_data_ptr(nullptr);
        br.b_transport(trans, delay);
        CHECK_EQ(trans.get_response_status(), tlm::TLM_GENERIC_ERROR_RESPONSE);
        trans.set_data_ptr(data);

        br.b_transport(trans, delay);
        CHECK_EQ(trans.get_response_status(), tlm::TLM_OK_RESPONSE);
        CHECK_EQ(reg.v, 0x04030201u);
    }

    /* --- OTP transport failure must not report PASS --- */
    {
        struct FailingOtp : OtpTarget {
            bool read_word(unsigned, uint32_t *) override { return false; }
            bool or_bits(unsigned, uint32_t) override { return false; }
        };
        FailingOtp bad_otp;
        SecdebugModule sd_fail("sd_fail");
        BootctrlModule bc_fail("bc_fail", &mem, &hsm, &sd_fail, &bad_otp);

        bc_fail.write_reg(0x00, 0x80020100);
        bc_fail.write_reg(0x04, 17);
        bc_fail.write_reg(0x18, 1);
        bc_fail.write_reg(0x08, 1);
        CHECK_EQ(bc_fail.result(), AUTOVSOC_BOOT_RESULT_BAD_ARG);
        CHECK_EQ(bc_fail.release(), 0);
        CHECK(bc_fail.irq());
    }

    if (failures == 0) {
        printf("ALL SECURE SYSTEMC TESTS PASSED\n");
        return 0;
    }
    fprintf(stderr, "%d test(s) FAILED\n", failures);
    return 1;
}
