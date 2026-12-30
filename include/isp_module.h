#pragma once

#include <systemc>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

#include "secure_mem.h"

namespace autovsoc {

// Auto-vSoC ISP functional pipeline (pass-through / RGB888->ARGB8888).
// Register map mirrors qemu hw/display/autovsoc-isp.c.
class IspModule : public sc_core::sc_module {
public:
    static constexpr uint32_t kMaxDim = 256;
    static constexpr uint32_t kIrqDone = 0;
    static constexpr uint32_t kIrqErr = 1;

    SecureMemory *mem;

    IspModule(sc_core::sc_module_name nm, SecureMemory *m)
        : sc_core::sc_module(nm), mem(m)
    {
    }

    void reset()
    {
        src_addr_ = dest_addr_ = 0;
        src_w_ = src_h_ = 0;
        src_stride_ = dest_stride_ = 0;
        src_format_ = dest_format_ = 0;
        config_ = 0;
        status_ = 0;
        irq_enable_ = 0;
        irq_status_ = 0;
    }

    bool irq() const { return (irq_status_ & irq_enable_) != 0; }

    uint32_t read_reg(uint32_t off) const
    {
        switch (off) {
        case 0x00: return src_addr_;
        case 0x04: return dest_addr_;
        case 0x08: return src_w_;
        case 0x0c: return src_h_;
        case 0x10: return src_stride_;
        case 0x14: return dest_stride_;
        case 0x18: return src_format_;
        case 0x1c: return dest_format_;
        case 0x20: return config_;
        case 0x28: return status_;
        case 0x2c: return irq_enable_;
        case 0x30: return irq_status_;
        default: return 0;
        }
    }

    void write_reg(uint32_t off, uint32_t val)
    {
        switch (off) {
        case 0x00: src_addr_ = val; break;
        case 0x04: dest_addr_ = val; break;
        case 0x08: src_w_ = val; break;
        case 0x0c: src_h_ = val; break;
        case 0x10: src_stride_ = val; break;
        case 0x14: dest_stride_ = val; break;
        case 0x18: src_format_ = val; break;
        case 0x1c: dest_format_ = val; break;
        case 0x20: config_ = val; break;
        case 0x24: run(); break;
        case 0x2c: irq_enable_ = val & 3u; break;
        case 0x34: irq_status_ &= ~(val & 3u); break;
        default: break;
        }
    }

private:
    void fail()
    {
        status_ = 1u << kIrqErr;
        irq_status_ |= 1u << kIrqErr;
    }

    void run()
    {
        uint32_t w = src_w_, h = src_h_;
        uint32_t bpp_in = src_format_ ? 4 : 3;
        uint32_t bpp_out = dest_format_ ? 4 : 3;

        status_ = 0;
        if (src_format_ > 1 || dest_format_ > 1 ||
            w == 0 || h == 0 || w > kMaxDim || h > kMaxDim ||
            src_stride_ < w * bpp_in || dest_stride_ < w * bpp_out ||
            (uint64_t)src_addr_ + (uint64_t)src_stride_ * h >
                0x100000000ULL ||
            (uint64_t)dest_addr_ + (uint64_t)dest_stride_ * h >
                0x100000000ULL) {
            fail();
            return;
        }
        if (src_format_ != dest_format_ &&
            !(src_format_ == 0 && dest_format_ == 1)) {
            fail();
            return;
        }
        if (config_ == 0 || !mem) {
            fail();
            return;
        }

        std::vector<uint8_t> in(w * bpp_in);
        std::vector<uint8_t> out(dest_stride_);
        for (uint32_t y = 0; y < h; y++) {
            if (!mem->read(src_addr_ + y * src_stride_, in.data(), in.size())) {
                fail();
                return;
            }
            std::fill(out.begin(), out.end(), 0);
            if (src_format_ == dest_format_) {
                std::memcpy(out.data(), in.data(), w * bpp_in);
            } else {
                for (uint32_t x = 0; x < w; x++) {
                    out[x * 4 + 0] = in[x * 3 + 2];
                    out[x * 4 + 1] = in[x * 3 + 1];
                    out[x * 4 + 2] = in[x * 3 + 0];
                    out[x * 4 + 3] = 0xff;
                }
            }
            if (!mem->write(dest_addr_ + y * dest_stride_, out.data(),
                            out.size())) {
                fail();
                return;
            }
        }
        status_ = 1u << kIrqDone;
        irq_status_ |= 1u << kIrqDone;
    }

    uint32_t src_addr_ = 0, dest_addr_ = 0;
    uint32_t src_w_ = 0, src_h_ = 0;
    uint32_t src_stride_ = 0, dest_stride_ = 0;
    uint32_t src_format_ = 0, dest_format_ = 0;
    uint32_t config_ = 0;
    uint32_t status_ = 0;
    uint32_t irq_enable_ = 0, irq_status_ = 0;
};

} // namespace autovsoc
