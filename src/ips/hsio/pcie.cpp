#include "ips/hsio/pcie.h"

#include <cstring>
#include <memory>

namespace autovsoc {

Pcie::Pcie(DmaFabric *fabric) : fabric_(fabric), bar_(kBarBytes, 0)
{
    reset();
}

void Pcie::reset()
{
    lanes_ = 1;
    state_ = LinkState::Detect;
    error_ = ErrorCode::None;
    std::memset(config_, 0, sizeof config_);
    config_[0] = 0x1b36u; // vendor
    config_[1] = 0x0001u; // device
    config_[2] = 0x060000u; // class
    bar_.assign(kBarBytes, 0);
    msi_status_ = 0;
    next_token_ = 1;
    tx_dma_count_ = 0;
    rx_dma_count_ = 0;
}

bool Pcie::fail(ErrorCode code, std::string *err, const char *msg)
{
    error_ = code;
    if (err) *err = msg;
    return false;
}

bool Pcie::set_lanes(uint32_t lanes, std::string *err)
{
    if (lanes != 1 && lanes != 4) {
        return fail(ErrorCode::BadConfig, err, "BAD_CONFIG");
    }
    lanes_ = lanes;
    return true;
}

bool Pcie::link_train(std::string *err)
{
    if (state_ == LinkState::Disabled) {
        return fail(ErrorCode::LinkDown, err, "LINK_DISABLED");
    }
    state_ = LinkState::Polling;
    state_ = LinkState::Configuration;
    state_ = LinkState::L0;
    error_ = ErrorCode::None;
    return true;
}

bool Pcie::inject_link_error(std::string *err)
{
    if (state_ != LinkState::L0) {
        return fail(ErrorCode::InvalidState, err, "INVALID_STATE");
    }
    state_ = LinkState::Recovery;
    error_ = ErrorCode::LinkDown;
    return true;
}

bool Pcie::recover_link(std::string *err)
{
    if (state_ != LinkState::Recovery && state_ != LinkState::Disabled) {
        return fail(ErrorCode::InvalidState, err, "INVALID_STATE");
    }
    return link_train(err);
}

bool Pcie::config_read(uint32_t offset, uint32_t *value) const
{
    if (!value || (offset & 3u) || offset > 0x3c) {
        return false;
    }
    *value = config_[offset / 4];
    return true;
}

bool Pcie::config_write(uint32_t offset, uint32_t value, std::string *err)
{
    if ((offset & 3u) || offset > 0x3c) {
        return fail(ErrorCode::BadAccess, err, "BAD_ACCESS");
    }
    if (offset == 0x10 || offset == 0x14) {
        const uint32_t shift = offset == 0x10 ? 0 : 32;
        if (shift == 0) {
            bar0_base_ = (bar0_base_ & 0xffffffff00000000ULL) | value;
        } else {
            bar0_base_ = (bar0_base_ & 0xffffffffULL) |
                         (static_cast<uint64_t>(value) << 32);
        }
    }
    config_[offset / 4] = value;
    return true;
}

bool Pcie::bar_write(uint32_t offset, uint32_t len,
                     const std::vector<uint8_t> &data, std::string *err)
{
    if (state_ != LinkState::L0) {
        return fail(ErrorCode::LinkDown, err, "LINK_DOWN");
    }
    if (data.size() != len || offset > bar_.size() || len > bar_.size() - offset) {
        return fail(ErrorCode::BadAccess, err, "BAD_ACCESS");
    }
    std::memcpy(bar_.data() + offset, data.data(), len);
    return true;
}

bool Pcie::bar_read(uint32_t offset, uint32_t len,
                    std::vector<uint8_t> &out) const
{
    if (state_ != LinkState::L0 || offset > bar_.size() ||
        len > bar_.size() - offset) {
        return false;
    }
    out.assign(bar_.begin() + offset, bar_.begin() + offset + len);
    return true;
}

bool Pcie::dma_write(uint64_t dest, const std::vector<uint8_t> &data,
                     uint32_t *token, std::string *err)
{
    if (state_ != LinkState::L0) {
        return fail(ErrorCode::LinkDown, err, "LINK_DOWN");
    }
    if (!fabric_ || data.empty()) {
        return fail(ErrorCode::DmaError, err, "DMA");
    }
    DmaPayloadHandle p = std::make_shared<DmaPayload>(data.begin(), data.end());
    DmaRequest r;
    r.command = DmaCommand::Write;
    r.address = dest;
    r.length = data.size();
    r.payload = p;
    r.attributes.logical_master_id = kMasterId;
    r.attributes.requester_id = kMasterId;
    r.attributes.stream_id = kStreamId;
    r.attributes.access_type = DmaAccessType::Write;
    r.attributes.security = SecurityState::NonSecure;
    r.attributes.privilege = PrivilegeLevel::Privileged;
    DmaFabricResult res = fabric_->submit(r);
    if (!res.ok() || res.bytes_completed != data.size()) {
        return fail(ErrorCode::DmaError, err, "DMA");
    }
    tx_dma_count_++;
    if (token) *token = next_token_++;
    return true;
}

bool Pcie::dma_read(uint64_t src, uint32_t len, std::vector<uint8_t> &out,
                    uint32_t *token, std::string *err)
{
    if (state_ != LinkState::L0) {
        return fail(ErrorCode::LinkDown, err, "LINK_DOWN");
    }
    if (!fabric_ || len == 0) {
        return fail(ErrorCode::DmaError, err, "DMA");
    }
    DmaPayloadHandle p = std::make_shared<DmaPayload>(len, uint8_t{0});
    DmaRequest r;
    r.command = DmaCommand::Read;
    r.address = src;
    r.length = len;
    r.payload = p;
    r.attributes.logical_master_id = kMasterId;
    r.attributes.requester_id = kMasterId;
    r.attributes.stream_id = kStreamId;
    r.attributes.access_type = DmaAccessType::Read;
    r.attributes.security = SecurityState::NonSecure;
    r.attributes.privilege = PrivilegeLevel::Privileged;
    DmaFabricResult res = fabric_->submit(r);
    if (!res.ok() || res.bytes_completed != len) {
        return fail(ErrorCode::DmaError, err, "DMA");
    }
    out.assign(p->begin(), p->end());
    rx_dma_count_++;
    if (token) *token = next_token_++;
    return true;
}

bool Pcie::raise_msi(uint32_t vector, std::string *err)
{
    if (state_ != LinkState::L0) {
        return fail(ErrorCode::LinkDown, err, "LINK_DOWN");
    }
    if (vector >= 32) {
        return fail(ErrorCode::BadConfig, err, "BAD_CONFIG");
    }
    msi_status_ |= (1u << vector);
    if (on_msi) on_msi(vector);
    return true;
}

} // namespace autovsoc
