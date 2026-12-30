#pragma once

#include <systemc>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#include "secure_mem.h"

namespace autovsoc {

// Auto-vSoC LDC (Lens Distortion Correction) functional model.
// Register map and interpolation match qemu hw/display/autovsoc-ldc.c.
class LdcModule : public sc_core::sc_module {
public:
    static constexpr uint32_t kMaxDim = 256;
    static constexpr uint32_t kIrqDone = 0;
    static constexpr uint32_t kIrqErr = 1;

    SecureMemory *mem;

    LdcModule(sc_core::sc_module_name nm, SecureMemory *m)
        : sc_core::sc_module(nm), mem(m)
    {
    }

    void reset()
    {
        src_addr_ = dest_addr_ = 0;
        src_w_ = src_h_ = 0;
        dest_w_ = dest_h_ = 0;
        src_stride_ = dest_stride_ = 0;
        format_ = 0;
        mode_ = 0;
        k1_ = 0;
        k2_ = 0;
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
        case 0x10: return dest_w_;
        case 0x14: return dest_h_;
        case 0x18: return src_stride_;
        case 0x1c: return dest_stride_;
        case 0x20: return format_;
        case 0x24: return mode_;
        case 0x28: return (uint32_t)k1_;
        case 0x2c: return (uint32_t)k2_;
        case 0x34: return status_;
        case 0x38: return irq_enable_;
        case 0x3c: return irq_status_;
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
        case 0x10: dest_w_ = val; break;
        case 0x14: dest_h_ = val; break;
        case 0x18: src_stride_ = val; break;
        case 0x1c: dest_stride_ = val; break;
        case 0x20: format_ = val; break;
        case 0x24: mode_ = val; break;
        case 0x28: k1_ = (int32_t)val; break;
        case 0x2c: k2_ = (int32_t)val; break;
        case 0x30: run(); break;
        case 0x38: irq_enable_ = val & 3u; break;
        case 0x40: irq_status_ &= ~(val & 3u); break;
        default: break;
        }
    }

private:
    void fail()
    {
        status_ = 1u << kIrqErr;
        irq_status_ |= 1u << kIrqErr;
    }

    static void sample(const uint8_t *src, int sw, int sh, int stride,
                       double sx, double sy, uint8_t out[3])
    {
        if (sx < 0) sx = 0;
        if (sy < 0) sy = 0;
        if (sx > sw - 1) sx = sw - 1;
        if (sy > sh - 1) sy = sh - 1;
        int x0 = (int)std::floor(sx);
        int y0 = (int)std::floor(sy);
        if (x0 > sw - 1) x0 = sw - 1;
        if (y0 > sh - 1) y0 = sh - 1;
        int x1 = std::min(x0 + 1, sw - 1);
        int y1 = std::min(y0 + 1, sh - 1);
        double wx = sx - x0;
        double wy = sy - y0;
        for (int c = 0; c < 3; c++) {
            double v00 = src[y0 * stride + x0 * 3 + c];
            double v10 = src[y0 * stride + x1 * 3 + c];
            double v01 = src[y1 * stride + x0 * 3 + c];
            double v11 = src[y1 * stride + x1 * 3 + c];
            double v = v00 * (1 - wx) * (1 - wy) + v10 * wx * (1 - wy) +
                       v01 * (1 - wx) * wy + v11 * wx * wy;
            int iv = (int)std::lround(v);
            out[c] = (uint8_t)std::max(0, std::min(255, iv));
        }
    }

    void run()
    {
        status_ = 0;
        if (format_ != 0 || mode_ > 1 ||
            src_w_ == 0 || src_h_ == 0 ||
            dest_w_ == 0 || dest_h_ == 0 ||
            src_w_ > kMaxDim || src_h_ > kMaxDim ||
            dest_w_ > kMaxDim || dest_h_ > kMaxDim ||
            src_stride_ < src_w_ * 3 ||
            dest_stride_ < dest_w_ * 3 ||
            (uint64_t)src_addr_ + (uint64_t)src_stride_ * src_h_ >
                0x100000000ULL ||
            (uint64_t)dest_addr_ + (uint64_t)dest_stride_ * dest_h_ >
                0x100000000ULL || !mem) {
            fail();
            return;
        }

        std::vector<uint8_t> src((size_t)src_stride_ * src_h_);
        std::vector<uint8_t> dst((size_t)dest_stride_ * dest_h_, 0);
        if (!mem->read(src_addr_, src.data(), src.size())) {
            fail();
            return;
        }

        double k1 = (double)k1_ / 65536.0;
        double k2 = (double)k2_ / 65536.0;
        double cxs = src_w_ / 2.0;
        double cys = src_h_ / 2.0;
        double cxd = dest_w_ / 2.0;
        double cyd = dest_h_ / 2.0;

        for (uint32_t py = 0; py < dest_h_; py++) {
            for (uint32_t dx = 0; dx < dest_w_; dx++) {
                double nx = (dx + 0.5 - cxd) / cxd;
                double ny = (py + 0.5 - cyd) / cyd;
                double scale = 1.0;

                if (mode_ == 1) {
                    double r2 = nx * nx + ny * ny;
                    scale = 1.0 + k1 * r2 + k2 * r2 * r2;
                }
                sample(src.data(), (int)src_w_, (int)src_h_, (int)src_stride_,
                       nx * scale * cxs + cxs - 0.5,
                       ny * scale * cys + cys - 0.5,
                       dst.data() + (size_t)py * dest_stride_ + dx * 3);
            }
        }

        if (!mem->write(dest_addr_, dst.data(), dst.size())) {
            fail();
            return;
        }
        status_ = 1u << kIrqDone;
        irq_status_ |= 1u << kIrqDone;
    }

    uint32_t src_addr_ = 0, dest_addr_ = 0;
    uint32_t src_w_ = 0, src_h_ = 0;
    uint32_t dest_w_ = 0, dest_h_ = 0;
    uint32_t src_stride_ = 0, dest_stride_ = 0;
    uint32_t format_ = 0, mode_ = 0;
    int32_t k1_ = 0, k2_ = 0;
    uint32_t status_ = 0;
    uint32_t irq_enable_ = 0, irq_status_ = 0;
};

} // namespace autovsoc
