#include "hsm_module.h"
#include <vector>

namespace autovsoc {

namespace {
bool guest_read(SecureMemory *mem, uint32_t addr, void *buf, size_t len)
{
    return mem && mem->read(addr, buf, len);
}

bool guest_write(SecureMemory *mem, uint32_t addr, const void *buf, size_t len)
{
    return mem && mem->write(addr, buf, len);
}
} // namespace

void HsmModule::reset()
{
    control_ = 0;
    status_ = 0;
    command_ = 0;
    source_addr_ = 0;
    dest_addr_ = 0;
    length_ = 0;
    key_slot_ = 0;
    algorithm_ = 0;
    result_status_ = 0;
    irq_status_ = 0;
    irq_enable_ = 0;
    security_event_ = 0;
    kv_.zeroize();
}

uint32_t HsmModule::capability() const
{
    uint32_t cap = AUTOVSOC_SEC_CAP_SHA256 | AUTOVSOC_SEC_CAP_HMAC |
                   AUTOVSOC_SEC_CAP_AES128_CTR |
                   AUTOVSOC_SEC_CAP_AES256_CTR |
                   AUTOVSOC_SEC_CAP_AES_CMAC;

    if (ecdsa.supported()) {
        cap |= AUTOVSOC_SEC_CAP_ECDSA_P256;
    }
    return cap;
}

uint32_t HsmModule::read_reg(uint32_t off)
{
    switch (off) {
    case 0x00: return 0x00010000u;
    case 0x04: return capability();
    case 0x08: return control_;
    case 0x0c: return status_;
    case 0x10: return command_;
    case 0x14: return source_addr_;
    case 0x18: return dest_addr_;
    case 0x1c: return length_;
    case 0x20: return key_slot_;
    case 0x24: return algorithm_;
    case 0x28: return result_status_;
    case 0x2c: return irq_status_;
    case 0x30: return irq_enable_;
    case 0x34: return 0;
    case 0x38: return security_event_;
    default: return 0;
    }
}

void HsmModule::write_reg(uint32_t off, uint32_t val)
{
    switch (off) {
    case 0x08:
        control_ = val;
        if (val & 2u) {
            security_event_ |= 1u;
            irq_status_ |= 4u;
        }
        break;
    case 0x10:
        run_command(val);
        break;
    case 0x14: source_addr_ = val; break;
    case 0x18: dest_addr_ = val; break;
    case 0x1c: length_ = val; break;
    case 0x20: key_slot_ = val; break;
    case 0x24: algorithm_ = val; break;
    case 0x30: irq_enable_ = val & 7u; break;
    case 0x34:
        irq_status_ &= ~(val & 7u);
        if (val & 4u) {
            security_event_ &= ~1u;
        }
        break;
    default:
        break;
    }
}

bool HsmModule::hmac_boot(unsigned slot, const uint8_t *msg, size_t len,
                          uint8_t out[32]) const
{
    uint8_t key[KeyVault::kMaxKey];
    size_t klen = 0;

    if (!kv_.get(slot, key, &klen)) {
        return false;
    }
    return CryptoEngine::hmac_sha256(key, klen, msg, len, out);
}

void HsmModule::run_command(uint32_t cmd)
{
    uint32_t rc = AUTOVSOC_SEC_RES_OK;
    uint32_t slot = key_slot_;

    command_ = cmd;
    status_ |= 1u;

    switch (cmd) {
    case AUTOVSOC_SEC_HSM_CMD_LOAD_KEY: {
        if (slot >= KeyVault::kSlots) {
            rc = AUTOVSOC_SEC_RES_BAD_SLOT;
            break;
        }
        if (length_ == 0 || length_ > KeyVault::kMaxKey) {
            rc = AUTOVSOC_SEC_RES_BAD_LEN;
            break;
        }
        std::vector<uint8_t> key(length_);
        if (!guest_read(mem, source_addr_, key.data(), key.size()) ||
            !kv_.load(slot, key.data(), key.size())) {
            rc = AUTOVSOC_SEC_RES_CRYPTO;
        }
        break;
    }
    case AUTOVSOC_SEC_HSM_CMD_SHA256: {
        if (length_ == 0 || length_ > kMaxBuf) {
            rc = AUTOVSOC_SEC_RES_BAD_LEN;
            break;
        }
        std::vector<uint8_t> src(length_);
        uint8_t dst[32];
        if (!guest_read(mem, source_addr_, src.data(), src.size()) ||
            !sha.compute(src.data(), src.size(), dst).ok ||
            !guest_write(mem, dest_addr_, dst, sizeof(dst))) {
            rc = AUTOVSOC_SEC_RES_CRYPTO;
        }
        break;
    }
    case AUTOVSOC_SEC_HSM_CMD_HMAC_SHA256: {
        if (slot >= KeyVault::kSlots || !kv_.valid(slot)) {
            rc = AUTOVSOC_SEC_RES_BAD_SLOT;
            break;
        }
        if (length_ == 0 || length_ > kMaxBuf) {
            rc = AUTOVSOC_SEC_RES_BAD_LEN;
            break;
        }
        uint8_t key[KeyVault::kMaxKey];
        size_t klen = 0;
        std::vector<uint8_t> src(length_);
        uint8_t dst[32];
        kv_.get(slot, key, &klen);
        if (!guest_read(mem, source_addr_, src.data(), src.size()) ||
            !CryptoEngine::hmac_sha256(key, klen, src.data(), src.size(), dst) ||
            !guest_write(mem, dest_addr_, dst, sizeof(dst))) {
            rc = AUTOVSOC_SEC_RES_CRYPTO;
        }
        break;
    }
    case AUTOVSOC_SEC_HSM_CMD_AES_CTR_ENC:
    case AUTOVSOC_SEC_HSM_CMD_AES_CTR_DEC: {
        if (slot >= KeyVault::kSlots || !kv_.valid(slot)) {
            rc = AUTOVSOC_SEC_RES_BAD_SLOT;
            break;
        }
        size_t klen = kv_.length(slot);
        if (klen != 16 && klen != 32) {
            rc = AUTOVSOC_SEC_RES_BAD_LEN;
            break;
        }
        if (length_ == 0 || length_ > kMaxBuf) {
            rc = AUTOVSOC_SEC_RES_BAD_LEN;
            break;
        }
        uint8_t key[KeyVault::kMaxKey], iv[16];
        std::vector<uint8_t> src(length_), dst(length_);
        kv_.get(slot, key, nullptr);
        if (!guest_read(mem, source_addr_, src.data(), src.size()) ||
            !guest_read(mem, source_addr_ + length_, iv, sizeof(iv)) ||
            !aes.ctr(key, klen, iv, src.data(), dst.data(), src.size()).ok ||
            !guest_write(mem, dest_addr_, dst.data(), dst.size())) {
            rc = AUTOVSOC_SEC_RES_CRYPTO;
        }
        break;
    }
    case AUTOVSOC_SEC_HSM_CMD_AES_CMAC: {
        if (slot >= KeyVault::kSlots || !kv_.valid(slot)) {
            rc = AUTOVSOC_SEC_RES_BAD_SLOT;
            break;
        }
        size_t klen = kv_.length(slot);
        if (klen != 16 && klen != 32) {
            rc = AUTOVSOC_SEC_RES_BAD_LEN;
            break;
        }
        if (length_ > kMaxBuf) {
            rc = AUTOVSOC_SEC_RES_BAD_LEN;
            break;
        }
        uint8_t key[KeyVault::kMaxKey], tag[16];
        std::vector<uint8_t> src(length_ ? length_ : 1);
        kv_.get(slot, key, nullptr);
        if (!guest_read(mem, source_addr_, src.data(), length_) ||
            !aes.cmac(key, klen, src.data(), length_, tag).ok ||
            !guest_write(mem, dest_addr_, tag, sizeof(tag))) {
            rc = AUTOVSOC_SEC_RES_CRYPTO;
        }
        break;
    }
    case AUTOVSOC_SEC_HSM_CMD_ECDSA_P256_VERIFY: {
        if (!ecdsa.supported()) {
            rc = AUTOVSOC_SEC_RES_UNSUPP;
            break;
        }
        if (slot >= KeyVault::kSlots || !kv_.valid(slot) ||
            kv_.length(slot) != 64) {
            rc = AUTOVSOC_SEC_RES_BAD_SLOT;
            break;
        }
        if (length_ != 96) {
            rc = AUTOVSOC_SEC_RES_BAD_LEN;
            break;
        }
        uint8_t pub[64];
        uint8_t buf[96];
        kv_.get(slot, pub, nullptr);
        if (!guest_read(mem, source_addr_, buf, sizeof(buf))) {
            rc = AUTOVSOC_SEC_RES_CRYPTO;
            break;
        }
        if (!ecdsa.verify(pub, buf, buf + 32).ok) {
            rc = AUTOVSOC_SEC_RES_VERIFY;
        }
        break;
    }
    default:
        rc = AUTOVSOC_SEC_RES_BAD_CMD;
        break;
    }

    status_ &= ~1u;
    result_status_ = rc;
    irq_status_ |= (rc == AUTOVSOC_SEC_RES_OK) ? 1u : 2u;
}

} // namespace autovsoc
