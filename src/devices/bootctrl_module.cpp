#include "devices/bootctrl_module.h"
#include "ips/sip/engines/crypto_engine.h"
#include <cstring>
#include <vector>

namespace autovsoc {

namespace {
constexpr unsigned kOtpHw = 14;
constexpr unsigned kOtpRollback = 15;
constexpr uint32_t kMaxImage = 65536;
constexpr uint32_t kMaxRollback = 24;
} // namespace

void BootctrlModule::reset()
{
    image_addr_ = 0;
    image_len_ = 0;
    image_counter_ = 0;
    result_ = 0;
    release_ = 0;
    irq_status_ = 0;
    memset(digest_, 0, sizeof(digest_));
}

bool BootctrlModule::stored_counter(uint32_t *out) const
{
    uint32_t bits = 0;
    uint32_t n = 0;

    if (!otp || !otp->read_word(kOtpRollback, &bits)) {
        return false;
    }
    bits &= 0xffffffu;
    while (bits) {
        n += bits & 1u;
        bits >>= 1;
    }
    if (out) {
        *out = n;
    }
    return true;
}

void BootctrlModule::run()
{
    uint8_t hmac[32];
    uint32_t res = AUTOVSOC_BOOT_RESULT_BAD_ARG;
    uint32_t stored = 0;
    uint32_t otp_hw = 0;
    std::vector<uint8_t> buf;

    release_ = 0;
    irq_status_ = 0;
    memset(digest_, 0, sizeof(digest_));
    if (!mem || !otp) {
        goto done;
    }
    if (image_len_ == 0 || image_len_ > kMaxImage ||
        (uint64_t)image_addr_ + image_len_ + 32 > 0x100000000ULL) {
        goto done;
    }
    buf.resize(image_len_);
    {
        uint8_t tag[32];
        if (!mem->read(image_addr_, buf.data(), buf.size()) ||
            !mem->read(image_addr_ + image_len_, tag, sizeof(tag))) {
            goto done;
        }
        if (!CryptoEngine::sha256(buf.data(), buf.size(), digest_)) {
            goto done;
        }
        if (!hsm || !hsm->hmac_boot(0, digest_, 32, hmac) ||
            memcmp(tag, hmac, 32) != 0) {
            res = AUTOVSOC_BOOT_RESULT_SIG_FAIL;
            goto done;
        }
    }
    if (!otp->read_word(kOtpHw, &otp_hw)) {
        goto done;
    }
    if (otp_hw & 1u) {
        res = AUTOVSOC_BOOT_RESULT_REVOKED;
        goto done;
    }
    if (secdebug && secdebug->state() == LIFECYCLE_RMA) {
        res = AUTOVSOC_BOOT_RESULT_LIFECYCLE_DENY;
        goto done;
    }
    if (image_counter_ > kMaxRollback) {
        goto done;
    }
    if (!stored_counter(&stored)) {
        goto done;
    }
    if (image_counter_ <= stored) {
        res = AUTOVSOC_BOOT_RESULT_ROLLBACK;
        goto done;
    }
    for (uint32_t i = stored; i < image_counter_; i++) {
        if (!otp->or_bits(kOtpRollback, 1u << i)) {
            goto done;
        }
    }
    release_ = 7;
    res = AUTOVSOC_BOOT_RESULT_PASS;

done:
    result_ = res;
    if (res != AUTOVSOC_BOOT_RESULT_PASS) {
        irq_status_ |= 1u;
    }
}

uint32_t BootctrlModule::read_reg(uint32_t off)
{
    switch (off) {
    case 0x00: return image_addr_;
    case 0x04: return image_len_;
    case 0x0c: return result_;
    case 0x10: return release_;
    case 0x14: {
        uint32_t n = 0;
        return stored_counter(&n) ? n : 0;
    }
    case 0x18: return image_counter_;
    case 0x44: return irq_status_;
    default:
        if (off >= 0x20 && off < 0x40 && (off & 3u) == 0) {
            uint32_t idx = (off - 0x20) / 4;
            return (uint32_t)digest_[idx * 4] |
                   ((uint32_t)digest_[idx * 4 + 1] << 8) |
                   ((uint32_t)digest_[idx * 4 + 2] << 16) |
                   ((uint32_t)digest_[idx * 4 + 3] << 24);
        }
        return 0;
    }
}

void BootctrlModule::write_reg(uint32_t off, uint32_t val)
{
    switch (off) {
    case 0x00: image_addr_ = val; break;
    case 0x04: image_len_ = val; break;
    case 0x08: run(); break;
    case 0x18: image_counter_ = val; break;
    case 0x48: irq_status_ &= ~(val & 1u); break;
    default: break;
    }
}

} // namespace autovsoc
