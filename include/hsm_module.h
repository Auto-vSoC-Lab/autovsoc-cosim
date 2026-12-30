#pragma once
#include <systemc>
#include <cstdint>
#include <cstddef>
#include "secure_mem.h"
#include "key_vault.h"
#include "sha_engine.h"
#include "aes_engine.h"
#include "ecdsa_engine.h"

namespace autovsoc {

#define AUTOVSOC_SEC_HSM_CMD_SHA256            1
#define AUTOVSOC_SEC_HSM_CMD_HMAC_SHA256       2
#define AUTOVSOC_SEC_HSM_CMD_AES_CTR_ENC       3
#define AUTOVSOC_SEC_HSM_CMD_AES_CTR_DEC       4
#define AUTOVSOC_SEC_HSM_CMD_AES_CMAC          5
#define AUTOVSOC_SEC_HSM_CMD_ECDSA_P256_VERIFY 6
#define AUTOVSOC_SEC_HSM_CMD_LOAD_KEY          7

#define AUTOVSOC_SEC_RES_OK        0
#define AUTOVSOC_SEC_RES_BAD_CMD   1
#define AUTOVSOC_SEC_RES_BAD_SLOT  2
#define AUTOVSOC_SEC_RES_BAD_LEN   3
#define AUTOVSOC_SEC_RES_CRYPTO    4
#define AUTOVSOC_SEC_RES_VERIFY    5
#define AUTOVSOC_SEC_RES_UNSUPP    6

#define AUTOVSOC_SEC_CAP_SHA256      (1u << 0)
#define AUTOVSOC_SEC_CAP_HMAC        (1u << 1)
#define AUTOVSOC_SEC_CAP_AES128_CTR  (1u << 2)
#define AUTOVSOC_SEC_CAP_AES256_CTR  (1u << 3)
#define AUTOVSOC_SEC_CAP_AES_CMAC    (1u << 4)
#define AUTOVSOC_SEC_CAP_ECDSA_P256  (1u << 5)

struct HsmModule : sc_core::sc_module {
    static constexpr uint32_t kMaxBuf = 4096;

    SecureMemory *mem;
    ShaEngine sha;
    AesEngine aes;
    EcdsaEngine ecdsa;

    explicit HsmModule(sc_core::sc_module_name nm, SecureMemory *m)
        : sc_core::sc_module(nm), mem(m),
          sha("sha"), aes("aes"), ecdsa("ecdsa") {}

    void reset();
    uint32_t read_reg(uint32_t off);
    void write_reg(uint32_t off, uint32_t val);
    uint32_t capability() const;
    uint32_t irq_status() const { return irq_status_; }
    uint32_t irq_enable() const { return irq_enable_; }
    uint32_t security_event() const { return security_event_; }
    bool irq_done() const { return (irq_status_ & 1u) && (irq_enable_ & 1u); }
    bool irq_err() const { return (irq_status_ & 2u) && (irq_enable_ & 2u); }
    bool irq_alert() const { return (irq_status_ & 4u) && (irq_enable_ & 4u); }
    bool hmac_boot(unsigned slot, const uint8_t *msg, size_t len,
                   uint8_t out[32]) const;
    void run_command(uint32_t cmd);

private:
    KeyVault kv_;
    uint32_t control_ = 0, status_ = 0, command_ = 0;
    uint32_t source_addr_ = 0, dest_addr_ = 0, length_ = 0;
    uint32_t key_slot_ = 0, algorithm_ = 0, result_status_ = 0;
    uint32_t irq_status_ = 0, irq_enable_ = 0, security_event_ = 0;
};

} // namespace autovsoc
