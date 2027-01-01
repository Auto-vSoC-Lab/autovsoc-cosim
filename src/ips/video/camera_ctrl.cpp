#include "ips/video/camera_ctrl.h"

namespace autovsoc {

CameraController::CameraController(I2cCamera *sensor,
                                   Deserializer *deserializer, CsiRx *csi,
                                   VideoSramPool *pool)
    : sensor_(sensor), deserializer_(deserializer), csi_(csi), pool_(pool)
{
    reset();
}

void CameraController::reset()
{
    enabled_ = false;
    input_ = 0;
    width_ = 8;
    height_ = 8;
    format_ = 0;
    frame_id_ = 0;
    seed_ = 0;
    vc_ = 0;
    busy_ = false;
    done_ = false;
    error_ = ErrorCode::None;
    irq_enable_ = 0;
    irq_status_ = 0;
    frames_done_ = 0;
    buffer_addr_ = 0;
    buffer_size_ = 0;
    last_frame_id_ = 0;
    link_lost_ = false;
    if (have_buffer_ && pool_) {
        pool_->release(buffer_id_);
    }
    buffer_id_ = 0;
    have_buffer_ = false;
    if (sensor_) {
        sensor_->i2c_write(sensor_->address(), I2cCamera::kRegStream, 0);
    }
    if (deserializer_) {
        deserializer_->reset();
    }
    if (csi_) {
        csi_->reset();
    }
    update_irq();
}

void CameraController::update_irq()
{
    if (on_irq_change) {
        on_irq_change();
    }
}

bool CameraController::fail(ErrorCode code, uint32_t irq_bits)
{
    error_ = code;
    irq_status_ |= irq_bits | kIrqError;
    busy_ = false;
    done_ = false;
    update_irq();
    return false;
}

uint32_t CameraController::read_reg(uint32_t offset) const
{
    switch (offset) {
    case 0x00: return kVersion;
    case 0x04: return enabled_ ? 1u : 0u;
    case 0x08: return input_;
    case 0x0c: return width_;
    case 0x10: return height_;
    case 0x14: return format_;
    case 0x18: return frame_id_;
    case 0x1c: return seed_;
    case 0x20: return vc_;
    case 0x24: return irq_enable_;
    case 0x28: return irq_status_;
    case 0x2c: return 0; // IRQ_CLEAR
    case 0x30: return (busy_ ? 1u : 0u) | (done_ ? 2u : 0u) |
                        (error_ != ErrorCode::None ? 4u : 0u) |
                        (link_lost_ ? 8u : 0u) |
                        (have_buffer_ ? 16u : 0u);
    case 0x34: return static_cast<uint32_t>(error_);
    case 0x38: return buffer_addr_;
    case 0x3c: return buffer_id_;
    case 0x40: return frames_done_;
    case 0x44: return buffer_size_;
    case 0x48: {
        if (!deserializer_ || input_ >= deserializer_->inputs()) {
            return 0;
        }
        switch (deserializer_->state(input_)) {
        case LinkState::Unlinked: return 0;
        case LinkState::Locked: return 1;
        case LinkState::LinkLost: return 2;
        }
        return 0;
    }
    default: return 0;
    }
}

void CameraController::write_reg(uint32_t offset, uint32_t value)
{
    switch (offset) {
    case 0x04:
        enabled_ = (value & 1u) != 0;
        if (value & 8u) {
            reset();
        }
        if (value & 4u) {
            if (have_buffer_ && pool_) {
                pool_->release(buffer_id_);
            }
            have_buffer_ = false;
            buffer_addr_ = 0;
            buffer_id_ = 0;
            buffer_size_ = 0;
        }
        if (value & 16u) {
            if (deserializer_) {
                deserializer_->link_reinit(input_);
            }
            link_lost_ = false;
            if (csi_) {
                csi_->write_reg(0x28, 0xau); // clear link+error latches
            }
            update_irq();
        }
        if (value & 2u) {
            capture();
        }
        break;
    case 0x08:
        if (deserializer_ && value < deserializer_->inputs()) {
            input_ = value;
        } else {
            error_ = ErrorCode::BadConfig;
        }
        break;
    case 0x0c:
        if (value > 0 && value <= CsiRx::kMaxWidth) {
            width_ = value;
        } else {
            error_ = ErrorCode::BadConfig;
        }
        break;
    case 0x10:
        if (value > 0 && value <= CsiRx::kMaxHeight) {
            height_ = value;
        } else {
            error_ = ErrorCode::BadConfig;
        }
        break;
    case 0x14:
        if (value <= 1) {
            format_ = value;
        } else {
            error_ = ErrorCode::BadConfig;
        }
        break;
    case 0x18:
        frame_id_ = value;
        break;
    case 0x1c:
        seed_ = value;
        break;
    case 0x20:
        if (value < 2) {
            vc_ = value;
        } else {
            error_ = ErrorCode::BadConfig;
        }
        break;
    case 0x24:
        irq_enable_ = value & 0xfu;
        update_irq();
        break;
    case 0x28:
        break; // RO
    case 0x2c: {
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

bool CameraController::capture()
{
    busy_ = true;
    done_ = false;
    error_ = ErrorCode::None;
    if (!enabled_) {
        return fail(ErrorCode::Disabled, 0);
    }
    if (!sensor_ || !deserializer_ || !csi_ || !pool_) {
        return fail(ErrorCode::BadConfig, 0);
    }
    if (width_ == 0 || height_ == 0 || format_ > 1) {
        return fail(ErrorCode::BadConfig, 0);
    }
    const uint32_t out_bytes = width_ * 3u * height_;
    if (out_bytes > CsiRx::kMaxFrameBytes) {
        return fail(ErrorCode::BufferCapacity, kIrqOverflow);
    }
    uint32_t bid = 0;
    uint64_t baddr = 0;
    VideoSramPool::Error pe = pool_->allocate(out_bytes, &bid, &baddr);
    if (pe != VideoSramPool::Error::Ok) {
        return fail(ErrorCode::BufferCapacity,
                    pe == VideoSramPool::Error::TooManyBuffers
                        ? kIrqOverflow : kIrqOverflow);
    }
    if (have_buffer_) {
        pool_->release(buffer_id_);
    }
    buffer_id_ = bid;
    buffer_addr_ = static_cast<uint32_t>(baddr);
    buffer_size_ = out_bytes;
    have_buffer_ = true;

    const uint8_t addr = sensor_->address();
    if (!sensor_->i2c_write(addr, I2cCamera::kRegMode, format_) ||
        !sensor_->i2c_write(addr, I2cCamera::kRegWidth, width_) ||
        !sensor_->i2c_write(addr, I2cCamera::kRegHeight, height_) ||
        !sensor_->i2c_write(addr, I2cCamera::kRegSeed, seed_) ||
        !sensor_->i2c_write(addr, I2cCamera::kRegStream, 1)) {
        return fail(ErrorCode::SensorNack, 0);
    }
    if (input_ >= deserializer_->inputs()) {
        return fail(ErrorCode::BadConfig, 0);
    }
    if (deserializer_->state(input_) != LinkState::Locked) {
        if (!deserializer_->lock(input_)) {
            return fail(ErrorCode::LinkDown, kIrqLink);
        }
    }

    csi_->set_memory(pool_);
    csi_->write_reg(0x04, 1); // enable
    csi_->write_reg(0x08, (vc_ & 3u) | (1u << 2)); // 2 VCs
    csi_->write_reg(0x0c, format_);
    csi_->write_reg(0x10, width_);
    csi_->write_reg(0x14, height_);
    csi_->write_reg(0x18, width_ * 3u);
    csi_->write_reg(0x1c, buffer_addr_);
    csi_->write_reg(0x20, 0xfu);
    csi_->write_reg(0x28, 0xfu);

    std::vector<uint8_t> payload;
    uint32_t row_bytes = 0;
    if (!sensor_->generate_frame(frame_id_, payload, &row_bytes)) {
        return fail(ErrorCode::SensorNack, 0);
    }
    DeserializerFrame frame;
    frame.frame_id = frame_id_;
    frame.width = width_;
    frame.height = height_;
    frame.format = format_;
    frame.row_bytes = row_bytes;
    frame.payload = payload;
    if (!deserializer_->transmit(input_, frame)) {
        link_lost_ = deserializer_->state(input_) == LinkState::LinkLost;
        return fail(ErrorCode::LinkDown, link_lost_ ? kIrqLink : 0);
    }
    std::vector<CsiPacket> packets =
        make_csi_packets(static_cast<uint8_t>(vc_),
                         static_cast<uint8_t>(format_), frame_id_, width_,
                         height_, row_bytes, payload);
    if (packets.empty()) {
        return fail(ErrorCode::BadConfig, 0);
    }
    for (const CsiPacket &p : packets) {
        if (!csi_->push_packet(p)) {
            const bool overflow =
                csi_->error_code() == CsiRx::ErrorCode::LineOverflow ||
                csi_->error_code() == CsiRx::ErrorCode::OverflowLimit;
            return fail(ErrorCode::CsiError,
                        overflow ? kIrqOverflow : 0);
        }
    }
    if (!csi_->busy() && csi_->error_code() == CsiRx::ErrorCode::None &&
        csi_->last_frame_id() == frame_id_) {
        busy_ = false;
        done_ = true;
        error_ = ErrorCode::None;
        last_frame_id_ = frame_id_;
        frames_done_++;
        irq_status_ |= kIrqDone;
        update_irq();
        return true;
    }
    return fail(ErrorCode::CsiError, 0);
}

bool CameraController::inject_link_loss(uint32_t input)
{
    if (!deserializer_ || !deserializer_->link_lost(input)) {
        return false;
    }
    link_lost_ = true;
    if (csi_) {
        csi_->link_lost();
    }
    fail(ErrorCode::LinkDown, kIrqLink);
    return true;
}

} // namespace autovsoc
