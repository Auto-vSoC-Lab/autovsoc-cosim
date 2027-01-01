#include "ips/video/i2c_camera.h"

#include <algorithm>

namespace autovsoc {

uint32_t camera_raw12_row_bytes(uint32_t width)
{
    return (width * 12u + 7u) / 8u;
}

uint32_t camera_raw12_pack(const uint16_t *samples, uint32_t count,
                           uint8_t *out, uint32_t out_len)
{
    const uint32_t need = camera_raw12_row_bytes(count);
    if (!samples || !out || out_len < need) {
        return 0;
    }
    std::fill(out, out + need, uint8_t{0});
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t v = samples[i] & 0xfffu;
        const uint32_t bit = i * 12u;
        for (uint32_t b = 0; b < 12; ++b) {
            if (v & (1u << b)) {
                const uint32_t pos = bit + b;
                out[pos / 8u] |= static_cast<uint8_t>(1u << (pos % 8u));
            }
        }
    }
    return need;
}

uint32_t camera_raw12_unpack(const uint8_t *in, uint32_t in_len,
                             uint16_t *samples, uint32_t max_samples)
{
    if (!in || !samples) {
        return 0;
    }
    const uint32_t available = in_len * 8u / 12u;
    const uint32_t count = std::min(available, max_samples);
    for (uint32_t i = 0; i < count; ++i) {
        uint16_t v = 0;
        const uint32_t bit = i * 12u;
        for (uint32_t b = 0; b < 12; ++b) {
            const uint32_t pos = bit + b;
            if (in[pos / 8u] & (1u << (pos % 8u))) {
                v |= static_cast<uint16_t>(1u << b);
            }
        }
        samples[i] = v;
    }
    return count;
}

I2cCamera::I2cCamera(uint8_t address) : address_(address)
{
}

bool I2cCamera::i2c_write(uint8_t addr, uint8_t reg, uint16_t value)
{
    if (addr != address_) {
        return false;
    }
    switch (reg) {
    case kRegChipId:
        return false; // read-only
    case kRegMode:
        if (value > 1) {
            return false; // unsupported format (YUV etc.) explicit NACK
        }
        format_ = value;
        return true;
    case kRegWidth:
        if (value == 0 || value > 1920) {
            return false;
        }
        width_ = value;
        return true;
    case kRegHeight:
        if (value == 0 || value > 1080) {
            return false;
        }
        height_ = value;
        return true;
    case kRegStream:
        if (value > 1) {
            return false;
        }
        stream_ = value != 0;
        return true;
    case kRegSeed:
        seed_ = value;
        return true;
    default:
        return false;
    }
}

bool I2cCamera::i2c_read(uint8_t addr, uint8_t reg, uint16_t *value) const
{
    if (addr != address_ || !value) {
        return false;
    }
    switch (reg) {
    case kRegChipId: *value = kChipId; return true;
    case kRegMode: *value = static_cast<uint16_t>(format_); return true;
    case kRegWidth: *value = static_cast<uint16_t>(width_); return true;
    case kRegHeight: *value = static_cast<uint16_t>(height_); return true;
    case kRegStream: *value = stream_ ? 1u : 0u; return true;
    case kRegSeed: *value = static_cast<uint16_t>(seed_); return true;
    default: return false;
    }
}

bool I2cCamera::generate_frame(uint32_t frame_id,
                               std::vector<uint8_t> &payload,
                               uint32_t *row_bytes) const
{
    if (!stream_ || (format_ > 1) || width_ == 0 || height_ == 0) {
        return false;
    }
    if (format_ == 0) {
        const uint32_t stride = width_ * 3u;
        payload.assign(static_cast<size_t>(stride) * height_, 0);
        for (uint32_t y = 0; y < height_; ++y) {
            for (uint32_t x = 0; x < width_; ++x) {
                uint8_t *p = payload.data() + y * stride + x * 3u;
                p[0] = static_cast<uint8_t>((x * 3u + y * 5u + frame_id + seed_) & 0xffu);
                p[1] = static_cast<uint8_t>((x * 7u + y * 2u + frame_id * 3u + seed_) & 0xffu);
                p[2] = static_cast<uint8_t>((x * 11u + y * 13u + frame_id * 5u + seed_) & 0xffu);
            }
        }
        if (row_bytes) {
            *row_bytes = stride;
        }
        return true;
    }
    const uint32_t rb = camera_raw12_row_bytes(width_);
    payload.assign(static_cast<size_t>(rb) * height_, 0);
    std::vector<uint16_t> samples(width_);
    for (uint32_t y = 0; y < height_; ++y) {
        for (uint32_t x = 0; x < width_; ++x) {
            samples[x] = static_cast<uint16_t>(
                (x * 37u + y * 73u + frame_id * 11u + seed_) & 0xfffu);
        }
        camera_raw12_pack(samples.data(), width_,
                          payload.data() + y * rb, rb);
    }
    if (row_bytes) {
        *row_bytes = rb;
    }
    return true;
}

} // namespace autovsoc
