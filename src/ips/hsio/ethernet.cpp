#include "ips/hsio/ethernet.h"

#include <cstring>
#include <memory>

namespace autovsoc {

EthernetMac::EthernetMac(DmaFabric *fabric, PtpClock *ptp)
    : fabric_(fabric), ptp_(ptp)
{
}

void EthernetMac::reset()
{
    speed_mbps_ = 1000;
    link_up_ = false;
    sgmii_up_ = false;
    tx_ring_.clear();
    rx_ring_.clear();
    error_ = ErrorCode::None;
    tx_frames_ = rx_frames_ = tx_errors_ = rx_overflow_ = 0;
    link_down_events_ = 0;
    irq_enable_ = irq_status_ = 0;
    tx_frame_id_ = rx_frame_id_ = 1;
    if (on_irq_change) on_irq_change();
}

bool EthernetMac::fail(ErrorCode code, uint32_t irq_bits, std::string *err,
                       const char *msg)
{
    error_ = code;
    irq_status_ |= irq_bits | 2u;
    if (err) *err = msg;
    if (on_irq_change) on_irq_change();
    return false;
}

bool EthernetMac::set_speed_mbps(uint32_t speed, std::string *err)
{
    if (speed != 100 && speed != 1000) {
        return fail(ErrorCode::BadConfig, 0, err, "BAD_CONFIG");
    }
    speed_mbps_ = speed;
    return true;
}

bool EthernetMac::dma_read(uint64_t addr, uint32_t len, std::vector<uint8_t> &out)
{
    if (!fabric_) return false;
    DmaPayloadHandle p = std::make_shared<DmaPayload>(len, uint8_t{0});
    DmaRequest r;
    r.command = DmaCommand::Read;
    r.address = addr;
    r.length = len;
    r.payload = p;
    r.attributes.logical_master_id = kMasterId;
    r.attributes.requester_id = kMasterId;
    r.attributes.stream_id = kStreamId;
    r.attributes.access_type = DmaAccessType::Read;
    r.attributes.security = SecurityState::NonSecure;
    r.attributes.privilege = PrivilegeLevel::Privileged;
    DmaFabricResult res = fabric_->submit(r);
    if (!res.ok() || res.bytes_completed != len) return false;
    out.assign(p->begin(), p->end());
    return true;
}

bool EthernetMac::dma_write(uint64_t addr, const std::vector<uint8_t> &in)
{
    if (!fabric_) return false;
    DmaPayloadHandle p = std::make_shared<DmaPayload>(in.begin(), in.end());
    DmaRequest r;
    r.command = DmaCommand::Write;
    r.address = addr;
    r.length = in.size();
    r.payload = p;
    r.attributes.logical_master_id = kMasterId;
    r.attributes.requester_id = kMasterId;
    r.attributes.stream_id = kStreamId;
    r.attributes.access_type = DmaAccessType::Write;
    r.attributes.security = SecurityState::NonSecure;
    r.attributes.privilege = PrivilegeLevel::Privileged;
    DmaFabricResult res = fabric_->submit(r);
    return res.ok() && res.bytes_completed == in.size();
}

bool EthernetMac::deliver_tx_to_peer(const std::vector<uint8_t> &frame)
{
    if (ptp_) {
        ptp_->capture_tx(tx_frame_id_);
    }
    tx_frame_id_++;
    if (on_tx) {
        on_tx(frame);
    }
    return true;
}

bool EthernetMac::run_tx(uint32_t *frames_sent, std::string *err)
{
    uint32_t sent = 0;
    for (EthernetTxDesc &desc : tx_ring_) {
        if (!desc.owned_by_device || desc.complete) continue;
        if (!link_up_ || !sgmii_up_) {
            link_down_events_++;
            desc.complete = true;
            desc.status = 1;
            tx_errors_++;
            if (err) *err = "LINK_DOWN";
            error_ = ErrorCode::LinkDown;
            irq_status_ |= 2u;
            if (on_irq_change) on_irq_change();
            if (frames_sent) *frames_sent = sent;
            return false;
        }
        if (desc.length == 0 || desc.length > kMaxFrameBytes) {
            desc.complete = true;
            desc.status = 2;
            tx_errors_++;
            error_ = ErrorCode::FrameTooLarge;
            irq_status_ |= 2u;
            if (err) *err = "FRAME_TOO_LARGE";
            if (on_irq_change) on_irq_change();
            if (frames_sent) *frames_sent = sent;
            return false;
        }
        std::vector<uint8_t> frame;
        if (!dma_read(desc.buffer_addr, desc.length, frame)) {
            desc.complete = true;
            desc.status = 3;
            tx_errors_++;
            error_ = ErrorCode::DmaError;
            irq_status_ |= 2u;
            if (err) *err = "DMA";
            if (on_irq_change) on_irq_change();
            if (frames_sent) *frames_sent = sent;
            return false;
        }
        deliver_tx_to_peer(frame);
        desc.complete = true;
        desc.status = 0;
        desc.owned_by_device = false;
        tx_frames_++;
        sent++;
    }
    if (sent) {
        irq_status_ |= 1u;
        if (on_irq_change) on_irq_change();
    }
    if (frames_sent) *frames_sent = sent;
    return true;
}

bool EthernetMac::run_rx(const std::vector<uint8_t> &frame, std::string *err)
{
    if (!link_up_ || !sgmii_up_) {
        link_down_events_++;
        return fail(ErrorCode::LinkDown, 2u, err, "LINK_DOWN");
    }
    if (frame.empty() || frame.size() > kMaxFrameBytes) {
        return fail(ErrorCode::FrameTooLarge, 2u, err, "FRAME_TOO_LARGE");
    }
    for (EthernetRxDesc &desc : rx_ring_) {
        if (!desc.owned_by_device || desc.complete) continue;
        if (desc.length < frame.size()) {
            continue;
        }
        if (!dma_write(desc.buffer_addr, frame)) {
            return fail(ErrorCode::DmaError, 2u, err, "DMA");
        }
        desc.length = static_cast<uint32_t>(frame.size());
        desc.complete = true;
        desc.status = 0;
        desc.owned_by_device = false;
        rx_frames_++;
        if (ptp_) {
            ptp_->capture_rx(rx_frame_id_);
        }
        rx_frame_id_++;
        irq_status_ |= 1u;
        if (on_irq_change) on_irq_change();
        return true;
    }
    rx_overflow_++;
    return fail(ErrorCode::NoDescriptor, 2u, err, "NO_DESCRIPTOR");
}

} // namespace autovsoc
