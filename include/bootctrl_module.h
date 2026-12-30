#pragma once
#include <systemc>
#include <cstdint>
#include <cstddef>
#include "secure_mem.h"
#include "hsm_module.h"
#include "secdebug_module.h"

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
    virtual uint32_t read_word(unsigned idx) = 0;
    virtual void or_bits(unsigned idx, uint32_t bits) = 0;
};

// Standalone OTP backing for the SystemC testbench (the QEMU OTP device is
// the real target in co-simulation).
class SimpleOtp : public OtpTarget {
public:
    uint32_t fuse[256] = {};

    uint32_t read_word(unsigned idx) override
    {
        return idx < 256 ? fuse[idx] : 0;
    }
    void or_bits(unsigned idx, uint32_t bits) override
    {
        if (idx < 256) {
            fuse[idx] |= bits;
        }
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
    uint32_t stored_counter() const;

    uint32_t image_addr_ = 0, image_len_ = 0, image_counter_ = 0;
    uint32_t result_ = 0, release_ = 0, irq_status_ = 0;
    uint8_t digest_[32] = {};
};

} // namespace autovsoc
