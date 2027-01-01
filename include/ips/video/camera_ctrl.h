#pragma once

#include <cstdint>
#include <functional>

#include "ips/video/csi_rx.h"
#include "ips/video/deserializer.h"
#include "ips/video/i2c_camera.h"
#include "memory/video_sram.h"

namespace autovsoc {

// Driver-style camera controller (Phase 6, hardware-local/test-only): I2C
// sensor config, deserializer link, CSI-RX packet assembly, video SRAM buffer
// allocation, IRQ status/W1C and reset/link-reinit.
class CameraController {
public:
    enum class ErrorCode : uint32_t {
        None = 0,
        Disabled = 1,
        BadConfig = 2,
        SensorNack = 3,
        LinkDown = 4,
        BufferCapacity = 5,
        CsiError = 6,
    };

    static constexpr uint32_t kVersion = 0x00010000;
    static constexpr uint32_t kIrqDone = 1u << 0;
    static constexpr uint32_t kIrqError = 1u << 1;
    static constexpr uint32_t kIrqOverflow = 1u << 2;
    static constexpr uint32_t kIrqLink = 1u << 3;

    CameraController(I2cCamera *sensor, Deserializer *deserializer,
                     CsiRx *csi, VideoSramPool *pool);

    void reset();
    uint32_t read_reg(uint32_t offset) const;
    void write_reg(uint32_t offset, uint32_t value);

    bool inject_link_loss(uint32_t input);
    bool irq() const { return (irq_status_ & irq_enable_) != 0; }
    uint32_t irq_status() const { return irq_status_; }
    ErrorCode error_code() const { return error_; }
    uint32_t frames_done() const { return frames_done_; }
    uint32_t buffer_addr() const { return buffer_addr_; }
    uint32_t buffer_id() const { return buffer_id_; }
    uint32_t buffer_size() const { return buffer_size_; }
    uint32_t last_frame_id() const { return last_frame_id_; }
    std::function<void()> on_irq_change;

private:
    bool capture();
    bool fail(ErrorCode code, uint32_t irq_bits);
    void update_irq();

    I2cCamera *sensor_;
    Deserializer *deserializer_;
    CsiRx *csi_;
    VideoSramPool *pool_;

    bool enabled_ = false;
    uint32_t input_ = 0;
    uint32_t width_ = 8;
    uint32_t height_ = 8;
    uint32_t format_ = 0;
    uint32_t frame_id_ = 0;
    uint32_t seed_ = 0;
    uint32_t vc_ = 0;

    bool busy_ = false;
    bool done_ = false;
    ErrorCode error_ = ErrorCode::None;
    uint32_t irq_enable_ = 0;
    uint32_t irq_status_ = 0;
    uint32_t frames_done_ = 0;
    uint32_t buffer_addr_ = 0;
    uint32_t buffer_id_ = 0;
    uint32_t buffer_size_ = 0;
    uint32_t last_frame_id_ = 0;
    bool have_buffer_ = false;
    bool link_lost_ = false;
};

} // namespace autovsoc
