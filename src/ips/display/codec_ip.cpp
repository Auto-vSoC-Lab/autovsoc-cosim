#include "ips/display/codec_ip.h"

#include <memory>

namespace autovsoc {

CodecIp::CodecIp(DmaFabric *fabric, uint32_t queue_depth)
    : fabric_(fabric), depth_(queue_depth ? queue_depth : 4)
{
    reset();
}

void CodecIp::reset()
{
    queue_.clear();
    error_ = ErrorCode::None;
    frames_done_ = 0;
    last_size_ = 0;
    irq_status_ = 0;
    if (on_irq_change) on_irq_change();
}

bool CodecIp::fail(ErrorCode code)
{
    error_ = code;
    irq_status_ |= 2u;
    if (on_irq_change) on_irq_change();
    return false;
}

bool CodecIp::submit(const CodecCommand &cmd, std::string *err)
{
    if (cmd.format != 0) {
        if (err) *err = "UNSUPPORTED_FORMAT";
        return fail(ErrorCode::UnsupportedFormat);
    }
    if (cmd.size == 0 || cmd.size > kMaxFrameBytes) {
        if (err) *err = "BAD_CONFIG";
        return fail(ErrorCode::BadConfig);
    }
    if (queue_.size() >= depth_) {
        if (err) *err = "QUEUE_FULL";
        error_ = ErrorCode::QueueFull;
        irq_status_ |= 2u;
        if (on_irq_change) on_irq_change();
        return false;
    }
    queue_.push_back(cmd);
    return true;
}

bool CodecIp::dma_read(uint64_t addr, uint32_t len, std::vector<uint8_t> &out)
{
    if (!fabric_) return false;
    DmaPayloadHandle p = std::make_shared<DmaPayload>(len, uint8_t{0});
    DmaRequest r;
    r.command = DmaCommand::Read;
    r.address = addr;
    r.length = len;
    r.payload = p;
    r.attributes.logical_master_id = 7;
    r.attributes.requester_id = 7;
    r.attributes.stream_id = 0x050;
    r.attributes.access_type = DmaAccessType::Read;
    r.attributes.security = SecurityState::NonSecure;
    r.attributes.privilege = PrivilegeLevel::Privileged;
    DmaFabricResult res = fabric_->submit(r);
    if (!res.ok() || res.bytes_completed != len) return false;
    out.assign(p->begin(), p->end());
    return true;
}

bool CodecIp::dma_write(uint64_t addr, const std::vector<uint8_t> &in)
{
    if (!fabric_) return false;
    DmaPayloadHandle p = std::make_shared<DmaPayload>(in.begin(), in.end());
    DmaRequest r;
    r.command = DmaCommand::Write;
    r.address = addr;
    r.length = in.size();
    r.payload = p;
    r.attributes.logical_master_id = 7;
    r.attributes.requester_id = 7;
    r.attributes.stream_id = 0x050;
    r.attributes.access_type = DmaAccessType::Write;
    r.attributes.security = SecurityState::NonSecure;
    r.attributes.privilege = PrivilegeLevel::Privileged;
    DmaFabricResult res = fabric_->submit(r);
    return res.ok() && res.bytes_completed == in.size();
}

bool CodecIp::step(std::string *err)
{
    if (queue_.empty()) return true;
    CodecCommand cmd = queue_.front();
    queue_.pop_front();
    error_ = ErrorCode::None;
    std::vector<uint8_t> in;
    if (!dma_read(cmd.src, cmd.size, in) || !dma_write(cmd.dest, in)) {
        if (err) *err = "DMA";
        return fail(ErrorCode::DmaError);
    }
    last_size_ = cmd.size;
    frames_done_++;
    irq_status_ |= 1u;
    if (on_irq_change) on_irq_change();
    return true;
}

bool CodecIp::run_all(std::string *err)
{
    while (!queue_.empty()) {
        if (!step(err)) return false;
    }
    return true;
}

} // namespace autovsoc
