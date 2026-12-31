#pragma once
#include <systemc>
#include <cstdint>
#include <cstddef>
#include "common/secure_mem.h"
#include "ips/sip/sip_ip.h"
#include "devices/secdebug_module.h"

namespace autovsoc {

#define AUTOVSOC_BOOT_RESULT_PASS           0
#define AUTOVSOC_BOOT_RESULT_SIG_FAIL       1
#define AUTOVSOC_BOOT_RESULT_ROLLBACK       2
#define AUTOVSOC_BOOT_RESULT_REVOKED        3
#define AUTOVSOC_BOOT_RESULT_LIFECYCLE_DENY 4
#define AUTOVSOC_BOOT_RESULT_BAD_ARG        5

class OtpTarget {
public:
    virtual ~OtpTarget() = default;
    virtual bool read_word(unsigned idx, uint32_t *val) = 0;
    virtual bool or_bits(unsigned idx, uint32_t bits) = 0;
};

// Standalone OTP backing for the SystemC testbench (the QEMU OTP device is
// the real target in co-simulation).
class SimpleOtp : public OtpTarget {
public:
    uint32_t fuse[256] = {};

    bool read_word(unsigned idx, uint32_t *val) override
    {
        if (idx >= 256) {
            return false;
        }
        if (val) {
            *val = fuse[idx];
        }
        return true;
    }
    bool or_bits(unsigned idx, uint32_t bits) override
    {
        if (idx >= 256) {
            return false;
        }
        fuse[idx] |= bits;
        return true;
    }
};

struct BootctrlModule : sc_core::sc_module {
    SecureMemory *mem;
    HsmModule *hsm;
    SecdebugModule *secdebug;
    OtpTarget *otp;

    BootctrlModule(sc_core::sc_module_name nm, SecureMemory *m, HsmModule *h,
                   SecdebugModule *sd, OtpTarget *o)
        : sc_core::sc_module(nm), mem(m), hsm(h), secdebug(sd), otp(o) {}

    void reset();
    uint32_t read_reg(uint32_t off);
    void write_reg(uint32_t off, uint32_t val);
    bool irq() const { return (irq_status_ & 1u) != 0; }
    uint32_t result() const { return result_; }
    uint32_t release() const { return release_; }

private:
    void run();
    bool stored_counter(uint32_t *out) const;

    uint32_t image_addr_ = 0, image_len_ = 0, image_counter_ = 0;
    uint32_t result_ = 0, release_ = 0, irq_status_ = 0;
    uint8_t digest_[32] = {};
};

} // namespace autovsoc
