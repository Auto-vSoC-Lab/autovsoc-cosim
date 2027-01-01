#include "ips/video/csi_rx.h"

#include <algorithm>
#include <cstring>

#include "ips/video/i2c_camera.h"

namespace autovsoc {

std::vector<CsiPacket> make_csi_packets(uint8_t vc, uint8_t data_type,
                                        uint32_t frame_id, uint32_t width,
                                        uint32_t height, uint32_t row_bytes,
                                        const std::vector<uint8_t> &payload)
{
    std::vector<CsiPacket> out;
    if (width == 0 || height == 0 || row_bytes == 0 ||
        payload.size() < static_cast<size_t>(row_bytes) * height) {
        return out;
    }
    CsiPacket start;
    start.type = CsiPacket::Type::FrameStart;
    start.vc = vc;
    start.data_type = data_type;
    start.frame_id = frame_id;
    out.push_back(start);
    for (uint32_t line = 0; line < height; ++line) {
        CsiPacket p;
        p.type = CsiPacket::Type::LineData;
        p.vc = vc;
        p.data_type = data_type;
        p.line = static_cast<uint16_t>(line);
        p.frame_id = frame_id;
        p.payload.assign(payload.begin() + line * row_bytes,
                         payload.begin() + (line + 1) * row_bytes);
        out.push_back(p);
    }
    CsiPacket end;
    end.type = CsiPacket::Type::FrameEnd;
    end.vc = vc;
    end.data_type = data_type;
    end.frame_id = frame_id;
    out.push_back(end);
    return out;
}

CsiRx::CsiRx(SecureMemory *mem)
    : mem_(mem),
      max_width_(kMaxWidth),
      max_height_(kMaxHeight),
      max_frame_bytes_(kMaxFrameBytes)
{
    reset();
}

void CsiRx::set_limits(uint32_t max_width, uint32_t max_height,
                       uint32_t max_frame_bytes)
{
    max_width_ = max_width ? max_width : kMaxWidth;
    max_height_ = max_height ? max_height : kMaxHeight;
    max_frame_bytes_ = max_frame_bytes ? max_frame_bytes : kMaxFrameBytes;
}

void CsiRx::reset()
{
    enabled_ = false;
    vc_ = 0;
    vc_count_ = 2;
    data_type_ = 0;
    width_ = 0;
    height_ = 0;
    dest_stride_ = 0;
    dest_addr_ = 0;
    busy_ = false;
    frame_id_ = 0;
    next_line_ = 0;
    lines_received_ = 0;
    last_frame_id_ = 0;
    dest_stride_active_ = 0;
    irq_enable_ = 0;
    irq_status_ = 0;
    error_ = ErrorCode::None;
    packet_errors_ = 0;
    overflow_count_ = 0;
    frames_completed_ = 0;
    link_lost_ = false;
    done_ = false;
    if (on_irq_change) {
        on_irq_change();
    }
}

void CsiRx::update_irq()
{
    if (on_irq_change) {
        on_irq_change();
    }
}

bool CsiRx::fail(ErrorCode code, bool overflow)
{
    error_ = code;
    packet_errors_++;
    if (overflow) {
        overflow_count_++;
        irq_status_ |= kIrqOverflow;
    }
    irq_status_ |= kIrqError;
    busy_ = false;
    done_ = false;
    update_irq();
    return false;
}

uint32_t CsiRx::read_reg(uint32_t offset) const
{
    switch (offset) {
    case 0x00: return kVersion;
    case 0x04: return enabled_ ? 1u : 0u;
    case 0x08: return (vc_ & 3u) | ((vc_count_ - 1u) << 2);
    case 0x0c: return data_type_;
    case 0x10: return width_;
    case 0x14: return height_;
    case 0x18: return dest_stride_;
    case 0x1c: return dest_addr_;
    case 0x20: return irq_enable_;
    case 0x24: return irq_status_;
    case 0x28: return 0; // IRQ_CLEAR write-only
    case 0x2c: return (busy_ ? 1u : 0u) | (done_ ? 2u : 0u) |
                        (error_ != ErrorCode::None ? 4u : 0u) |
                        (link_lost_ ? 8u : 0u);
    case 0x30: return last_frame_id_;
    case 0x34: return lines_received_;
    case 0x38: return static_cast<uint32_t>(error_);
    case 0x3c: return packet_errors_;
    case 0x40: return overflow_count_;
    case 0x44: return frames_completed_;
    default: return 0;
    }
}

void CsiRx::write_reg(uint32_t offset, uint32_t value)
{
    switch (offset) {
    case 0x04:
        enabled_ = (value & 1u) != 0;
        break;
    case 0x08: {
        const uint32_t vc = value & 3u;
        const uint32_t count = ((value >> 2) & 3u) + 1u;
        if (vc < count && count >= 1 && count <= 4) {
            vc_ = vc;
            vc_count_ = count;
        } else {
            error_ = ErrorCode::BadVc;
        }
        break;
    }
    case 0x0c:
        data_type_ = value;
        if (value > 1) {
            error_ = ErrorCode::UnsupportedFormat;
        }
        break;
    case 0x10:
        if (value > 0 && value <= max_width_) {
            width_ = value;
        } else {
            error_ = ErrorCode::UnsupportedFormat;
        }
        break;
    case 0x14:
        if (value > 0 && value <= max_height_) {
            height_ = value;
        } else {
            error_ = ErrorCode::OverflowLimit;
        }
        break;
    case 0x18:
        dest_stride_ = value;
        break;
    case 0x1c:
        dest_addr_ = value;
        break;
    case 0x20:
        irq_enable_ = value & 0xfu;
        update_irq();
        break;
    case 0x24:
        break; // RO
    case 0x28: {
        const uint32_t clr = value & 0xfu;
        irq_status_ &= ~clr;
        if (clr & kIrqError) {
            error_ = ErrorCode::None;
        }
        if (clr & kIrqLink) {
            link_lost_ = false;
        }
        update_irq();
        break;
    }
    default:
        break;
    }
}

bool CsiRx::start_frame(const CsiPacket &pkt)
{
    if (!enabled_) {
        return fail(ErrorCode::Disabled);
    }
    if (pkt.vc >= vc_count_ || pkt.vc != vc_) {
        return fail(ErrorCode::BadVc);
    }
    if (pkt.data_type != data_type_ || pkt.data_type > 1) {
        return fail(ErrorCode::UnsupportedFormat);
    }
    if (busy_) {
        return fail(ErrorCode::UnexpectedPacket);
    }
    if (width_ == 0 || height_ == 0 || !mem_) {
        return fail(ErrorCode::Disabled);
    }
    const uint32_t packed_stride = width_ * 3u;
    const uint32_t stride = dest_stride_ ? dest_stride_ : packed_stride;
    if (stride < packed_stride) {
        return fail(ErrorCode::PayloadLength);
    }
    const uint64_t frame_bytes = static_cast<uint64_t>(stride) * height_;
    if (frame_bytes > max_frame_bytes_ ||
        frame_bytes > 0xffffffffull ||
        static_cast<uint64_t>(dest_addr_) + frame_bytes > 0x100000000ULL) {
        return fail(ErrorCode::OverflowLimit, true);
    }
    busy_ = true;
    done_ = false;
    error_ = ErrorCode::None;
    link_lost_ = false;
    frame_id_ = pkt.frame_id;
    next_line_ = 0;
    lines_received_ = 0;
    dest_stride_active_ = stride;
    return true;
}

bool CsiRx::line_data(const CsiPacket &pkt)
{
    if (!busy_) {
        return fail(ErrorCode::UnexpectedPacket);
    }
    if (pkt.vc != vc_ || pkt.data_type != data_type_) {
        return fail(ErrorCode::BadVc);
    }
    if (pkt.line != next_line_) {
        if (pkt.line >= height_) {
            return fail(ErrorCode::LineOverflow, true);
        }
        return fail(ErrorCode::UnexpectedPacket);
    }
    if (pkt.line >= height_) {
        return fail(ErrorCode::LineOverflow, true);
    }
    const uint32_t expected_in =
        data_type_ == 0 ? width_ * 3u : camera_raw12_row_bytes(width_);
    if (pkt.payload.size() != expected_in) {
        return fail(ErrorCode::PayloadLength);
    }
    std::vector<uint8_t> rgb(width_ * 3u);
    if (data_type_ == 0) {
        std::memcpy(rgb.data(), pkt.payload.data(), rgb.size());
    } else {
        std::vector<uint16_t> samples(width_);
        const uint32_t got = camera_raw12_unpack(
            pkt.payload.data(), static_cast<uint32_t>(pkt.payload.size()),
            samples.data(), width_);
        if (got != width_) {
            return fail(ErrorCode::PayloadLength);
        }
        for (uint32_t x = 0; x < width_; ++x) {
            const uint8_t g = static_cast<uint8_t>((samples[x] >> 4) & 0xffu);
            rgb[x * 3u + 0] = g;
            rgb[x * 3u + 1] = g;
            rgb[x * 3u + 2] = g;
        }
    }
    const uint32_t dst_addr = dest_addr_ + pkt.line * dest_stride_active_;
    if (!mem_->write(dst_addr, rgb.data(), rgb.size())) {
        return fail(ErrorCode::TargetError);
    }
    next_line_++;
    lines_received_ = next_line_;
    return true;
}

bool CsiRx::frame_end(const CsiPacket &pkt)
{
    if (!busy_) {
        return fail(ErrorCode::UnexpectedPacket);
    }
    if (pkt.vc != vc_ || pkt.data_type != data_type_) {
        return fail(ErrorCode::BadVc);
    }
    if (lines_received_ != height_) {
        return fail(ErrorCode::FrameIncomplete);
    }
    busy_ = false;
    done_ = true;
    last_frame_id_ = frame_id_;
    frames_completed_++;
    irq_status_ |= kIrqDone;
    update_irq();
    return true;
}

bool CsiRx::push_packet(const CsiPacket &pkt)
{
    if (link_lost_) {
        return fail(ErrorCode::LinkLost);
    }
    switch (pkt.type) {
    case CsiPacket::Type::FrameStart: return start_frame(pkt);
    case CsiPacket::Type::LineData: return line_data(pkt);
    case CsiPacket::Type::FrameEnd: return frame_end(pkt);
    }
    return fail(ErrorCode::UnexpectedPacket);
}

void CsiRx::link_lost()
{
    link_lost_ = true;
    busy_ = false;
    done_ = false;
    error_ = ErrorCode::LinkLost;
    packet_errors_++;
    irq_status_ |= kIrqLink | kIrqError;
    update_irq();
}

} // namespace autovsoc
