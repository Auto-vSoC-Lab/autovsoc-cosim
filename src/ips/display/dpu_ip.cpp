#include "ips/display/dpu_ip.h"

#include <cstring>
#include <memory>

namespace autovsoc {

DpuIp::DpuIp(DmaFabric *fabric) : fabric_(fabric)
{
    reset();
}

void DpuIp::reset()
{
    out_w_ = out_h_ = out_stride_ = 0;
    output_addr_ = 0;
    background_ = 0;
    for (DpuPlane &p : planes_) {
        p = DpuPlane{};
    }
    busy_ = false;
    error_ = ErrorCode::None;
    underflow_count_ = 0;
    overflow_count_ = 0;
    frames_done_ = 0;
    irq_status_ = 0;
    last_output_.clear();
    if (on_irq_change) on_irq_change();
}

bool DpuIp::fail(ErrorCode code)
{
    error_ = code;
    busy_ = false;
    irq_status_ |= 2u;
    if (on_irq_change) on_irq_change();
    return false;
}

bool DpuIp::configure_output(uint32_t width, uint32_t height,
                             uint32_t stride, std::string *err)
{
    if (width == 0 || height == 0 || width > kMaxWidth || height > kMaxHeight) {
        if (err) *err = "BAD_CONFIG";
        return false;
    }
    const uint32_t min_stride = width * 4u;
    if (stride && stride < min_stride) {
        if (err) *err = "BAD_CONFIG";
        return false;
    }
    out_w_ = width;
    out_h_ = height;
    out_stride_ = stride ? stride : min_stride;
    if (static_cast<uint64_t>(out_stride_) * out_h_ > kMaxFrameBytes) {
        error_ = ErrorCode::Overflow;
        overflow_count_++;
        if (err) *err = "OVERFLOW";
        return false;
    }
    return true;
}

bool DpuIp::set_plane(uint32_t index, const DpuPlane &plane, std::string *err)
{
    if (index >= kPlanes) {
        if (err) *err = "BAD_CONFIG";
        return false;
    }
    if (plane.enable && plane.format > 1) {
        error_ = ErrorCode::UnsupportedFormat;
        if (err) *err = "UNSUPPORTED_FORMAT";
        return false;
    }
    if (plane.enable && (plane.width == 0 || plane.height == 0 ||
                         plane.width > kMaxWidth || plane.height > kMaxHeight)) {
        if (err) *err = "BAD_CONFIG";
        return false;
    }
    const uint32_t bpp = plane.format == 0 ? 3u : 4u;
    if (plane.enable && plane.stride < plane.width * bpp) {
        if (err) *err = "BAD_CONFIG";
        return false;
    }
    planes_[index] = plane;
    return true;
}

bool DpuIp::dma_read(uint64_t addr, uint32_t len, std::vector<uint8_t> &out)
{
    if (!fabric_) return false;
    DmaPayloadHandle p = std::make_shared<DmaPayload>(len, uint8_t{0});
    DmaRequest r;
    r.command = DmaCommand::Read;
    r.address = addr;
    r.length = len;
    r.payload = p;
    r.attributes.logical_master_id = 6;
    r.attributes.requester_id = 6;
    r.attributes.stream_id = 0x040;
    r.attributes.access_type = DmaAccessType::Read;
    r.attributes.security = SecurityState::NonSecure;
    r.attributes.privilege = PrivilegeLevel::Privileged;
    DmaFabricResult res = fabric_->submit(r);
    if (!res.ok() || res.bytes_completed != len) return false;
    out.assign(p->begin(), p->end());
    return true;
}

bool DpuIp::dma_write(uint64_t addr, const std::vector<uint8_t> &in)
{
    if (!fabric_) return false;
    DmaPayloadHandle p = std::make_shared<DmaPayload>(in.begin(), in.end());
    DmaRequest r;
    r.command = DmaCommand::Write;
    r.address = addr;
    r.length = in.size();
    r.payload = p;
    r.attributes.logical_master_id = 6;
    r.attributes.requester_id = 6;
    r.attributes.stream_id = 0x040;
    r.attributes.access_type = DmaAccessType::Write;
    r.attributes.security = SecurityState::NonSecure;
    r.attributes.privilege = PrivilegeLevel::Privileged;
    DmaFabricResult res = fabric_->submit(r);
    return res.ok() && res.bytes_completed == in.size();
}

bool DpuIp::commit(std::string *err)
{
    if (out_w_ == 0 || out_h_ == 0) {
        if (err) *err = "BAD_CONFIG";
        return fail(ErrorCode::BadConfig);
    }
    busy_ = true;
    error_ = ErrorCode::None;
    const size_t out_bytes = static_cast<size_t>(out_stride_) * out_h_;
    std::vector<uint8_t> out(out_bytes, 0);
    for (uint32_t y = 0; y < out_h_; ++y) {
        for (uint32_t x = 0; x < out_w_; ++x) {
            const size_t o = y * out_stride_ + x * 4u;
            out[o + 0] = static_cast<uint8_t>(background_ & 0xff);
            out[o + 1] = static_cast<uint8_t>((background_ >> 8) & 0xff);
            out[o + 2] = static_cast<uint8_t>((background_ >> 16) & 0xff);
            out[o + 3] = 0xff;
        }
    }
    std::vector<std::vector<uint8_t>> plane_data(kPlanes);
    for (uint32_t i = 0; i < kPlanes; ++i) {
        const DpuPlane &pl = planes_[i];
        if (!pl.enable) continue;
        const uint64_t bytes = static_cast<uint64_t>(pl.stride) * pl.height;
        if (bytes > kMaxFrameBytes) {
            overflow_count_++;
            if (err) *err = "OVERFLOW";
            return fail(ErrorCode::Overflow);
        }
        if (!dma_read(pl.addr, static_cast<uint32_t>(bytes), plane_data[i])) {
            underflow_count_++;
            if (err) *err = "UNDERFLOW";
            return fail(ErrorCode::Underflow);
        }
    }
    for (uint32_t i = 0; i < kPlanes; ++i) {
        const DpuPlane &pl = planes_[i];
        if (!pl.enable) continue;
        const uint32_t bpp = pl.format == 0 ? 3u : 4u;
        const uint32_t alpha = pl.opacity > 255 ? 255 : pl.opacity;
        for (uint32_t oy = 0; oy < out_h_; ++oy) {
            for (uint32_t ox = 0; ox < out_w_; ++ox) {
                const uint32_t sx = static_cast<uint32_t>(
                    (static_cast<uint64_t>(ox) * pl.width) / out_w_);
                const uint32_t sy = static_cast<uint32_t>(
                    (static_cast<uint64_t>(oy) * pl.height) / out_h_);
                const uint8_t *p = plane_data[i].data() + sy * pl.stride + sx * bpp;
                const size_t o = oy * out_stride_ + ox * 4u;
                const uint32_t rgb[3] = {
                    pl.format == 0 ? p[2] : p[2],
                    p[1],
                    pl.format == 0 ? p[0] : p[0],
                };
                // Canonical plane pixel order is [R,G,B] for RGB888 and
                // [B,G,R,x] for XRGB8888 little-endian; convert to XRGB8888.
                const uint32_t r = pl.format == 0 ? p[0] : p[2];
                const uint32_t g = p[1];
                const uint32_t b = pl.format == 0 ? p[2] : p[0];
                (void)rgb;
                out[o + 2] = static_cast<uint8_t>((out[o + 2] * (255 - alpha) + r * alpha) / 255);
                out[o + 1] = static_cast<uint8_t>((out[o + 1] * (255 - alpha) + g * alpha) / 255);
                out[o + 0] = static_cast<uint8_t>((out[o + 0] * (255 - alpha) + b * alpha) / 255);
                out[o + 3] = 0xff;
            }
        }
    }
    if (output_addr_ && !dma_write(output_addr_, out)) {
        if (err) *err = "DMA";
        return fail(ErrorCode::DmaError);
    }
    last_output_ = out;
    frames_done_++;
    busy_ = false;
    error_ = ErrorCode::None;
    irq_status_ |= 1u;
    if (on_frame) on_frame(last_output_);
    if (on_irq_change) on_irq_change();
    return true;
}

} // namespace autovsoc
