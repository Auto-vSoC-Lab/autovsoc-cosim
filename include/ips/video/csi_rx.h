#pragma once

#include <cstdint>
#include <functional>
#include <vector>

#include "common/secure_mem.h"

namespace autovsoc {

struct CsiPacket {
    enum class Type : uint32_t { FrameStart = 0, LineData = 1, FrameEnd = 2 };
    Type type = Type::FrameStart;
    uint8_t vc = 0;
    uint8_t data_type = 0; // 0 RGB888, 1 RAW12
    uint16_t line = 0;
    uint32_t frame_id = 0;
    std::vector<uint8_t> payload;
};

// Builds start/line/end packets from a formatted frame. row_bytes is the
// source row size (RGB888: width*3; RAW12: ceil(width*12/8)).
std::vector<CsiPacket> make_csi_packets(uint8_t vc, uint8_t data_type,
                                        uint32_t frame_id, uint32_t width,
                                        uint32_t height, uint32_t row_bytes,
                                        const std::vector<uint8_t> &payload);

// Reduced CSI-RX (Phase 6, hardware-local/test-only): packet/frame assembly,
// VC/data-type selection, RAW12->RGB888 scalar conversion, line/error/overflow
// counters, destination DMA through a SecureMemory target, IRQ status/W1C.
class CsiRx {
public:
    enum class ErrorCode : uint32_t {
        None = 0,
        Disabled = 1,
        BadVc = 2,
        UnsupportedFormat = 3,
        UnexpectedPacket = 4,
        LineOverflow = 5,
        PayloadLength = 6,
        TargetError = 7,
        FrameIncomplete = 8,
        LinkLost = 9,
        OverflowLimit = 10,
    };

    static constexpr uint32_t kVersion = 0x00010000;
    static constexpr uint32_t kIrqDone = 1u << 0;
    static constexpr uint32_t kIrqError = 1u << 1;
    static constexpr uint32_t kIrqOverflow = 1u << 2;
    static constexpr uint32_t kIrqLink = 1u << 3;
    static constexpr uint32_t kMaxWidth = 1280;
    static constexpr uint32_t kMaxHeight = 720;
    static constexpr uint32_t kMaxFrameBytes = 1u << 20;

    explicit CsiRx(SecureMemory *mem = nullptr);
    void set_memory(SecureMemory *mem) { mem_ = mem; }
    void set_limits(uint32_t max_width, uint32_t max_height,
                    uint32_t max_frame_bytes);

    void reset();
    uint32_t read_reg(uint32_t offset) const;
    void write_reg(uint32_t offset, uint32_t value);

    // Returns false on a protocol/config/target error (error state latched).
    bool push_packet(const CsiPacket &pkt);
    void link_lost();

    bool irq() const { return (irq_status_ & irq_enable_) != 0; }
    uint32_t irq_status() const { return irq_status_; }
    uint32_t irq_enable() const { return irq_enable_; }
    ErrorCode error_code() const { return error_; }
    uint32_t frames_completed() const { return frames_completed_; }
    uint32_t packet_errors() const { return packet_errors_; }
    uint32_t overflow_count() const { return overflow_count_; }
    uint32_t last_frame_id() const { return last_frame_id_; }
    uint32_t line_count() const { return lines_received_; }
    bool busy() const { return busy_; }

    std::function<void()> on_irq_change;

private:
    bool fail(ErrorCode code, bool overflow = false);
    bool start_frame(const CsiPacket &pkt);
    bool line_data(const CsiPacket &pkt);
    bool frame_end(const CsiPacket &pkt);
    void update_irq();

    SecureMemory *mem_;
    uint32_t max_width_;
    uint32_t max_height_;
    uint32_t max_frame_bytes_;
    bool enabled_ = false;
    uint32_t vc_ = 0;
    uint32_t vc_count_ = 2;
    uint32_t data_type_ = 0;
    uint32_t width_ = 0;
    uint32_t height_ = 0;
    uint32_t dest_stride_ = 0;
    uint32_t dest_addr_ = 0;

    bool busy_ = false;
    uint32_t frame_id_ = 0;
    uint32_t next_line_ = 0;
    uint32_t lines_received_ = 0;
    uint32_t last_frame_id_ = 0;
    uint32_t dest_stride_active_ = 0;

    uint32_t irq_enable_ = 0;
    uint32_t irq_status_ = 0;
    ErrorCode error_ = ErrorCode::None;
    uint32_t packet_errors_ = 0;
    uint32_t overflow_count_ = 0;
    uint32_t frames_completed_ = 0;
    bool link_lost_ = false;
    bool done_ = false;
};

} // namespace autovsoc
