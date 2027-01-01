#include "ips/npu/npu_ip.h"

#include <cstring>
#include <memory>
#include <vector>

namespace autovsoc {

NpuIp::NpuIp(DmaFabric *fabric, uint32_t local_sram_bytes,
             uint32_t queue_depth)
    : fabric_(fabric), sram_(local_sram_bytes), scheduler_(queue_depth)
{
    reset();
}

void NpuIp::reset()
{
    scheduler_.reset();
    sram_.reset();
    busy_ = false;
    done_ = false;
    error_ = ErrorCode::None;
    irq_status_ = 0;
    bytes_read_ = 0;
    bytes_written_ = 0;
    ops_count_ = 0;
    commands_done_ = 0;
    std::memset(descriptor_, 0, sizeof descriptor_);
    update_irq();
}

void NpuIp::update_irq()
{
    if (on_irq_change) {
        on_irq_change();
    }
}

bool NpuIp::fail(ErrorCode code)
{
    error_ = code;
    busy_ = false;
    done_ = false;
    irq_status_ |= 2u;
    update_irq();
    return false;
}

uint32_t NpuIp::read_reg(uint32_t offset) const
{
    if (offset >= 0x40 && offset < 0x40 + sizeof(descriptor_)) {
        return descriptor_[(offset - 0x40) / 4];
    }
    switch (offset) {
    case 0x00: return kVersion;
    case 0x04: return enabled_ ? 1u : 0u;
    case 0x08: return (busy_ ? 1u : 0u) | (done_ ? 2u : 0u) |
                        (error_ != ErrorCode::None ? 4u : 0u) |
                        (scheduler_.full() ? 8u : 0u);
    case 0x0c: return irq_enable_;
    case 0x10: return irq_status_;
    case 0x14: return 0;
    case 0x18: return static_cast<uint32_t>(error_);
    case 0x1c: return scheduler_.pending();
    case 0x20: return static_cast<uint32_t>(bytes_read_);
    case 0x24: return static_cast<uint32_t>(bytes_written_);
    case 0x28: return static_cast<uint32_t>(ops_count_);
    case 0x2c: return static_cast<uint32_t>(commands_done_);
    default: return 0;
    }
}

void NpuIp::write_reg(uint32_t offset, uint32_t value)
{
    if (offset >= 0x40 && offset < 0x40 + sizeof(descriptor_)) {
        descriptor_[(offset - 0x40) / 4] = value;
        return;
    }
    switch (offset) {
    case 0x04:
        enabled_ = (value & 1u) != 0;
        if (value & 4u) {
            reset();
        }
        if (value & 2u) {
            NpuCommand cmd;
            cmd.opcode = descriptor_[0];
            cmd.dtype = descriptor_[1];
            cmd.src_addr = static_cast<uint64_t>(descriptor_[2]) |
                           (static_cast<uint64_t>(descriptor_[3]) << 32);
            cmd.dest_addr = static_cast<uint64_t>(descriptor_[4]) |
                            (static_cast<uint64_t>(descriptor_[5]) << 32);
            cmd.weights_addr = static_cast<uint64_t>(descriptor_[6]) |
                               (static_cast<uint64_t>(descriptor_[7]) << 32);
            cmd.aux_addr = static_cast<uint64_t>(descriptor_[8]) |
                           (static_cast<uint64_t>(descriptor_[9]) << 32);
            cmd.m = descriptor_[10];
            cmd.n = descriptor_[11];
            cmd.k = descriptor_[12];
            cmd.h = descriptor_[13];
            cmd.w = descriptor_[14];
            cmd.c = descriptor_[15];
            cmd.oc = descriptor_[16];
            cmd.stride = descriptor_[17];
            cmd.pad = descriptor_[18];
            cmd.count = descriptor_[19];
            cmd.stream_id = static_cast<uint16_t>(descriptor_[20]);
            cmd.context_id = static_cast<uint16_t>(descriptor_[21]);
            cmd.token = descriptor_[22];
            if (submit(cmd, nullptr)) {
                while (!scheduler_.empty()) {
                    if (!step(nullptr)) {
                        break;
                    }
                }
            }
        }
        break;
    case 0x0c:
        irq_enable_ = value & 3u;
        update_irq();
        break;
    case 0x10:
        break;
    case 0x14:
        irq_status_ &= ~(value & 3u);
        if ((value & 2u) && error_ != ErrorCode::None) {
            error_ = ErrorCode::None;
        }
        update_irq();
        break;
    default:
        break;
    }
}

bool NpuIp::dma_read(uint64_t addr, uint32_t len, const DmaAttributes &attrs,
                     std::vector<uint8_t> &out)
{
    if (!fabric_ || len == 0) {
        return len == 0;
    }
    DmaPayloadHandle payload = std::make_shared<DmaPayload>(len, uint8_t{0});
    DmaRequest r;
    r.command = DmaCommand::Read;
    r.address = addr;
    r.length = len;
    r.payload = payload;
    r.attributes = attrs;
    r.attributes.access_type = DmaAccessType::Read;
    DmaFabricResult res = fabric_->submit(r);
    if (!res.ok() || res.bytes_completed != len) {
        return false;
    }
    out.assign(payload->begin(), payload->end());
    bytes_read_ += res.bytes_completed;
    return true;
}

bool NpuIp::dma_write(uint64_t addr, const std::vector<uint8_t> &in,
                      const DmaAttributes &attrs)
{
    if (!fabric_ || in.empty()) {
        return true;
    }
    DmaPayloadHandle payload = std::make_shared<DmaPayload>(in.begin(), in.end());
    DmaRequest r;
    r.command = DmaCommand::Write;
    r.address = addr;
    r.length = in.size();
    r.payload = payload;
    r.attributes = attrs;
    r.attributes.access_type = DmaAccessType::Write;
    DmaFabricResult res = fabric_->submit(r);
    if (!res.ok() || res.bytes_completed != in.size()) {
        return false;
    }
    bytes_written_ += res.bytes_completed;
    return true;
}

bool NpuIp::submit(const NpuCommand &cmd, std::string *err)
{
    if (!enabled_) {
        fail(ErrorCode::Disabled);
        if (err) *err = "DISABLED";
        return false;
    }
    if (!NpuEngine::supported_op(cmd.opcode)) {
        fail(ErrorCode::BadOpcode);
        if (err) *err = "UNSUPPORTED_OP";
        return false;
    }
    if (!NpuEngine::supported_dtype(cmd.dtype)) {
        fail(ErrorCode::BadDtype);
        if (err) *err = "UNSUPPORTED_DTYPE";
        return false;
    }
    NpuParams p;
    p.m = cmd.m; p.n = cmd.n; p.k = cmd.k;
    p.h = cmd.h; p.w = cmd.w; p.c = cmd.c; p.oc = cmd.oc;
    p.stride = cmd.stride; p.pad = cmd.pad; p.count = cmd.count;
    size_t sl = 0, wl = 0, xl = 0, dl = 0;
    std::string perr;
    if (!NpuEngine::plan(cmd.opcode, static_cast<NpuDtype>(cmd.dtype), p,
                         sl, wl, xl, dl, &perr)) {
        error_ = ErrorCode::BadShape;
        irq_status_ |= 2u;
        update_irq();
        if (err) *err = perr;
        return false;
    }
    const uint64_t total = static_cast<uint64_t>(sl) + wl + dl;
    if (sl > kMaxTensorBytes || wl > kMaxTensorBytes || dl > kMaxTensorBytes ||
        total > sram_.size()) {
        fail(ErrorCode::SramOverflow);
        if (err) *err = "SRAM_OVERFLOW";
        return false;
    }
    if (!scheduler_.submit(cmd, err)) {
        error_ = ErrorCode::QueueFull;
        irq_status_ |= 2u;
        update_irq();
        return false;
    }
    return true;
}

bool NpuIp::step(std::string *err)
{
    NpuCommand cmd;
    if (!scheduler_.pop(cmd)) {
        return true;
    }
    if (!enabled_) {
        if (err) *err = "DISABLED";
        return fail(ErrorCode::Disabled);
    }
    busy_ = true;
    done_ = false;
    error_ = ErrorCode::None;
    NpuParams p;
    p.m = cmd.m; p.n = cmd.n; p.k = cmd.k;
    p.h = cmd.h; p.w = cmd.w; p.c = cmd.c; p.oc = cmd.oc;
    p.stride = cmd.stride; p.pad = cmd.pad; p.count = cmd.count;
    size_t sl = 0, wl = 0, xl = 0, dl = 0;
    std::string perr;
    if (!NpuEngine::plan(cmd.opcode, static_cast<NpuDtype>(cmd.dtype), p,
                         sl, wl, xl, dl, &perr)) {
        if (err) *err = perr;
        return fail(ErrorCode::Unsupported);
    }
    const uint32_t src_off = 0;
    const uint32_t weights_off = static_cast<uint32_t>(sl);
    const uint32_t out_off = static_cast<uint32_t>(sl + wl);
    if (static_cast<uint64_t>(sl + wl + dl) > sram_.size()) {
        if (err) *err = "SRAM_OVERFLOW";
        return fail(ErrorCode::SramOverflow);
    }
    DmaAttributes attrs;
    attrs.logical_master_id = 4;
    attrs.requester_id = 4;
    attrs.stream_id = cmd.stream_id ? cmd.stream_id : 0x020;
    attrs.security = SecurityState::NonSecure;
    attrs.privilege = PrivilegeLevel::Privileged;
    std::vector<uint8_t> src_buf, w_buf, aux_buf, out_buf(dl, 0);
    if (sl && !dma_read(cmd.src_addr, static_cast<uint32_t>(sl), attrs, src_buf)) {
        if (err) *err = "DMA_SRC";
        return fail(ErrorCode::DmaError);
    }
    if (wl && !dma_read(cmd.weights_addr, static_cast<uint32_t>(wl), attrs, w_buf)) {
        if (err) *err = "DMA_WEIGHTS";
        return fail(ErrorCode::DmaError);
    }
    if (xl && !dma_read(cmd.aux_addr, static_cast<uint32_t>(xl), attrs, aux_buf)) {
        if (err) *err = "DMA_AUX";
        return fail(ErrorCode::DmaError);
    }
    if (sl && !sram_.write(src_off, src_buf.data(), sl)) {
        return fail(ErrorCode::SramOverflow);
    }
    if (wl && !sram_.write(weights_off, w_buf.data(), wl)) {
        return fail(ErrorCode::SramOverflow);
    }
    if (!NpuEngine::execute(cmd.opcode, static_cast<NpuDtype>(cmd.dtype), p,
                            src_buf.data(), src_buf.size(), w_buf.data(),
                            w_buf.size(), aux_buf.data(), aux_buf.size(),
                            out_buf.data(), out_buf.size(), &perr)) {
        if (err) *err = perr;
        return fail(ErrorCode::BadShape);
    }
    if (dl && !sram_.write(out_off, out_buf.data(), dl)) {
        return fail(ErrorCode::SramOverflow);
    }
    if (dl && !dma_write(cmd.dest_addr, out_buf, attrs)) {
        if (err) *err = "DMA_DEST";
        return fail(ErrorCode::DmaError);
    }
    ops_count_++;
    commands_done_++;
    busy_ = false;
    done_ = true;
    error_ = ErrorCode::None;
    irq_status_ |= 1u;
    update_irq();
    return true;
}

bool NpuIp::run_all(std::string *err)
{
    while (!scheduler_.empty()) {
        if (!step(err)) {
            return false;
        }
    }
    return true;
}

} // namespace autovsoc
