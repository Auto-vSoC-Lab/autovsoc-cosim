#pragma once

#include <cstdint>
#include <vector>

namespace autovsoc {

// Reduced camera sensor + I2C register model (Phase 6, hardware-local/test-only).
// RAW12 format is packed as a little-endian 12-bit sample bitstream, row bytes
// = ceil(width * 12 / 8); RGB888 rows are width * 3 bytes.
class I2cCamera {
public:
    static constexpr uint8_t kDefaultAddress = 0x36;
    static constexpr uint16_t kChipId = 0x1200;
    static constexpr uint8_t kRegChipId = 0x00;
    static constexpr uint8_t kRegMode = 0x04;
    static constexpr uint8_t kRegWidth = 0x08;
    static constexpr uint8_t kRegHeight = 0x0c;
    static constexpr uint8_t kRegStream = 0x10;
    static constexpr uint8_t kRegSeed = 0x14;

    explicit I2cCamera(uint8_t address = kDefaultAddress);

    uint8_t address() const { return address_; }

    // I2C model: wrong address or invalid register/value returns false (NACK).
    bool i2c_write(uint8_t addr, uint8_t reg, uint16_t value);
    bool i2c_read(uint8_t addr, uint8_t reg, uint16_t *value) const;

    uint32_t width() const { return width_; }
    uint32_t height() const { return height_; }
    uint32_t format() const { return format_; }
    uint32_t seed() const { return seed_; }
    bool streaming() const { return stream_; }

    // Deterministic synthetic frame generator (requires streaming enabled and
    // supported format 0=RGB888 / 1=RAW12). Returns false explicitly otherwise.
    bool generate_frame(uint32_t frame_id, std::vector<uint8_t> &payload,
                        uint32_t *row_bytes = nullptr) const;

private:
    uint8_t address_;
    uint32_t format_ = 0; // 0 RGB888, 1 RAW12
    uint32_t width_ = 8;
    uint32_t height_ = 8;
    uint32_t seed_ = 0;
    bool stream_ = false;
};

uint32_t camera_raw12_row_bytes(uint32_t width);
uint32_t camera_raw12_pack(const uint16_t *samples, uint32_t count,
                           uint8_t *out, uint32_t out_len);
uint32_t camera_raw12_unpack(const uint8_t *in, uint32_t in_len,
                             uint16_t *samples, uint32_t max_samples);

} // namespace autovsoc
