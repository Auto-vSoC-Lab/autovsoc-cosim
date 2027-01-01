#include "ips/display/gpu_ip.h"

#include <algorithm>
#include <memory>

namespace autovsoc {

GpuIp::GpuIp(DmaFabric *fabric, uint32_t queue_depth)
    : fabric_(fabric), depth_(queue_depth ? queue_depth : 4)
{
    reset();
}

void GpuIp::reset()
{
    queue_.clear();
    busy_ = false;
    done_ = false;
    error_ = ErrorCode::None;
    irq_status_ = 0;
    executed_ = 0;
    bytes_moved_ = 0;
    if (on_irq_change) on_irq_change();
}
bool GpuIp::fail(ErrorCode code)
{
    error_ = code;
    busy_ = false;
    done_ = false;
    irq_status_ |= 2u;
    if (on_irq_change) on_irq_change();
    return false;
}

bool GpuIp::submit(const GpuCommand &cmd, std::string *err)
{
    if (cmd.op > GpuCommand::Op::Compose) {
        fail(ErrorCode::UnsupportedOp);
        if (err) *err = "UNSUPPORTED_OP";
        return false;
    }
    if (cmd.format > 1) {
        fail(ErrorCode::UnsupportedFormat);
        if (err) *err = "UNSUPPORTED_FORMAT";
        return false;
    }
    if (cmd.width == 0 || cmd.height == 0 || cmd.width > kMaxDim ||
        cmd.height > kMaxDim) {
        fail(ErrorCode::BadConfig);
        if (err) *err = "BAD_CONFIG";
        return false;
    }
    if (queue_.size() >= depth_) {
        error_ = ErrorCode::QueueFull;
        irq_status_ |= 2u;
        if (on_irq_change) on_irq_change();
        if (err) *err = "QUEUE_FULL";
        return false;
    }
    queue_.push_back(cmd);
    return true;
}

bool GpuIp::dma_read(uint64_t addr, uint32_t len, std::vector<uint8_t> &out)
{
    if (!fabric_) return false;
    DmaPayloadHandle p = std::make_shared<DmaPayload>(len, uint8_t{0});
    DmaRequest r;
    r.command = DmaCommand::Read;
    r.address = addr;
    r.length = len;
    r.payload = p;
    r.attributes.logical_master_id = 5;
    r.attributes.requester_id = 5;
    r.attributes.stream_id = 0x030;
    r.attributes.access_type = DmaAccessType::Read;
    r.attributes.security = SecurityState::NonSecure;
    r.attributes.privilege = PrivilegeLevel::Privileged;
    DmaFabricResult res = fabric_->submit(r);
    if (!res.ok() || res.bytes_completed != len) return false;
    out.assign(p->begin(), p->end());
    bytes_moved_ += res.bytes_completed;
    return true;
}

bool GpuIp::dma_write(uint64_t addr, const std::vector<uint8_t> &in)
{
    if (!fabric_) return false;
    DmaPayloadHandle p = std::make_shared<DmaPayload>(in.begin(), in.end());
    DmaRequest r;
    r.command = DmaCommand::Write;
    r.address = addr;
    r.length = in.size();
    r.payload = p;
    r.attributes.logical_master_id = 5;
    r.attributes.requester_id = 5;
    r.attributes.stream_id = 0x030;
    r.attributes.access_type = DmaAccessType::Write;
    r.attributes.security = SecurityState::NonSecure;
    r.attributes.privilege = PrivilegeLevel::Privileged;
    DmaFabricResult res = fabric_->submit(r);
    if (!res.ok() || res.bytes_completed != in.size()) return false;
    bytes_moved_ += res.bytes_completed;
    return true;
}

bool GpuIp::step(std::string *err)
{
    if (queue_.empty()) return true;
    GpuCommand cmd = queue_.front();
    queue_.pop_front();
    busy_ = true;
    done_ = false;
    error_ = ErrorCode::None;
    const uint32_t bpp = cmd.format == 0 ? 3u : 4u;
    const uint32_t row = cmd.width * bpp;
    const uint32_t src_stride = cmd.src_stride ? cmd.src_stride : row;
    const uint32_t dst_stride = cmd.dest_stride ? cmd.dest_stride : row;
    if (src_stride < row || dst_stride < row) {
        if (err) *err = "BAD_CONFIG";
        return fail(ErrorCode::BadConfig);
    }
    const uint64_t bytes = static_cast<uint64_t>(src_stride) * cmd.height;
    if (bytes > kMaxFrameBytes) {
        if (err) *err = "OVERFLOW";
        return fail(ErrorCode::Overflow);
    }
    if (cmd.op == GpuCommand::Op::Fill) {
        std::vector<uint8_t> out(static_cast<size_t>(dst_stride) * cmd.height, 0);
        for (uint32_t y = 0; y < cmd.height; ++y) {
            for (uint32_t x = 0; x < cmd.width; ++x) {
                uint8_t *p = out.data() + y * dst_stride + x * bpp;
                if (bpp == 4) {
                    p[0] = static_cast<uint8_t>(cmd.color & 0xff);
                    p[1] = static_cast<uint8_t>((cmd.color >> 8) & 0xff);
                    p[2] = static_cast<uint8_t>((cmd.color >> 16) & 0xff);
                    p[3] = 0xff;
                } else {
                    p[0] = static_cast<uint8_t>((cmd.color >> 16) & 0xff);
                    p[1] = static_cast<uint8_t>((cmd.color >> 8) & 0xff);
                    p[2] = static_cast<uint8_t>(cmd.color & 0xff);
                }
            }
        }
        if (!dma_write(cmd.dest, out)) {
            if (err) *err = "DMA";
            return fail(ErrorCode::DmaError);
        }
    } else if (cmd.op == GpuCommand::Op::Copy) {
        std::vector<uint8_t> in;
        if (!dma_read(cmd.src, static_cast<uint32_t>(bytes), in) ||
            !dma_write(cmd.dest, in)) {
            if (err) *err = "DMA";
            return fail(ErrorCode::DmaError);
        }
    } else {
        // Blit / Compose: row-wise operations with optional alpha composition.
        std::vector<uint8_t> src_buf, aux_buf, out_buf(static_cast<size_t>(dst_stride) * cmd.height, 0);
        if (!dma_read(cmd.src, static_cast<uint32_t>(bytes), src_buf)) {
            if (err) *err = "DMA";
            return fail(ErrorCode::DmaError);
        }
        if (cmd.op == GpuCommand::Op::Compose) {
            if (!dma_read(cmd.aux, static_cast<uint32_t>(bytes), aux_buf)) {
                if (err) *err = "DMA";
                return fail(ErrorCode::DmaError);
            }
            for (uint32_t y = 0; y < cmd.height; ++y) {
                for (uint32_t x = 0; x < cmd.width; ++x) {
                    for (uint32_t c = 0; c < bpp; ++c) {
                        if (c == 3) {
                            out_buf[y * dst_stride + x * bpp + c] = 0xff;
                            continue;
                        }
                        const uint32_t s = y * src_stride + x * bpp + c;
                        const uint32_t a = y * src_stride + x * bpp + c;
                        const uint32_t s_pix = (src_stride * y + x * bpp);
                        const uint32_t a_pix = s_pix;
                        const uint32_t d_pix = (out_buf[y * dst_stride + x * bpp + c] = 0);
                        (void)s; (void)a; (void)d_pix;
                        const uint32_t sv = src_buf[s_pix + c];
                        const uint32_t av = aux_buf[a_pix + c];
                        out_buf[y * dst_stride + x * bpp + c] =
                            static_cast<uint8_t>((sv * cmd.alpha +
                                                  av * (255 - cmd.alpha)) / 255);
                    }
                }
            }
        } else {
            for (uint32_t y = 0; y < cmd.height; ++y) {
                std::copy(src_buf.begin() + y * src_stride,
                          src_buf.begin() + y * src_stride + row,
                          out_buf.begin() + y * dst_stride);
            }
        }
        if (!dma_write(cmd.dest, out_buf)) {
            if (err) *err = "DMA";
            return fail(ErrorCode::DmaError);
        }
    }
    busy_ = false;
    done_ = true;
    executed_++;
    irq_status_ |= 1u;
    if (on_irq_change) on_irq_change();
    return true;
}

bool GpuIp::run_all(std::string *err)
{
    while (!queue_.empty()) {
        if (!step(err)) return false;
    }
    return true;
}

} // namespace autovsoc
