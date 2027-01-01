#include "ips/hsio/can.h"

#include <algorithm>

namespace autovsoc {

CanController::CanController(uint32_t rx_queue)
    : rx_queue_(rx_queue ? rx_queue : 8)
{
}

bool CanBus::attach(CanController *node)
{
    if (!node || std::find(nodes_.begin(), nodes_.end(), node) != nodes_.end()) {
        return false;
    }
    nodes_.push_back(node);
    node->attach(this);
    return true;
}

void CanBus::detach(CanController *node)
{
    nodes_.erase(std::remove(nodes_.begin(), nodes_.end(), node), nodes_.end());
    if (node && node->bus_ == this) {
        node->bus_ = nullptr;
    }
}

void CanBus::reset()
{
    for (CanController *n : nodes_) {
        n->reset();
    }
}

void CanBus::broadcast(CanController *from, const CanFrame &frame)
{
    for (CanController *n : nodes_) {
        if (n != from) {
            n->deliver(frame);
        }
    }
}

bool CanController::configure_bit_timing(uint32_t nominal_kbps,
                                         uint32_t data_kbps, std::string *err)
{
    if (nominal_kbps == 0 || nominal_kbps > 1000 || data_kbps == 0 ||
        data_kbps > 8000) {
        error_ = ErrorCode::BadConfig;
        if (err) *err = "BAD_CONFIG";
        return false;
    }
    nominal_kbps_ = nominal_kbps;
    data_kbps_ = data_kbps;
    return true;
}

void CanController::add_filter(uint32_t id, uint32_t mask)
{
    filters_.push_back({id, mask});
}

void CanController::clear_filters()
{
    filters_.clear();
}

bool CanController::accepts(uint32_t id) const
{
    if (filters_.empty()) {
        return true;
    }
    for (const auto &f : filters_) {
        if ((id & f.second) == (f.first & f.second)) {
            return true;
        }
    }
    return false;
}

bool CanController::send(const CanFrame &frame, std::string *err)
{
    if (bus_off_) {
        error_ = ErrorCode::BusOff;
        if (err) *err = "BUS_OFF";
        return false;
    }
    if (!bus_) {
        error_ = ErrorCode::NotAttached;
        if (err) *err = "NOT_ATTACHED";
        return false;
    }
    if (frame.data.size() > 64 || (!frame.fd && frame.data.size() > 8) ||
        (!frame.extended && frame.id > 0x7ffu) ||
        (frame.extended && frame.id > 0x1fffffffu)) {
        error_ = ErrorCode::BadConfig;
        if (err) *err = "BAD_CONFIG";
        return false;
    }
    tx_frames_++;
    bus_->broadcast(this, frame);
    return true;
}

bool CanController::receive(CanFrame &out, std::string *err)
{
    if (rx_.empty()) {
        if (err) *err = "RX_EMPTY";
        return false;
    }
    out = rx_.front();
    rx_.pop_front();
    return true;
}

bool CanController::deliver(const CanFrame &frame)
{
    if (!accepts(frame.id)) {
        return true; // filtered out, not an error
    }
    if (rx_.size() >= rx_queue_) {
        rx_overflow_++;
        error_ = ErrorCode::RxOverflow;
        return false;
    }
    rx_.push_back(frame);
    rx_frames_++;
    return true;
}

void CanController::inject_tx_error(uint32_t increment)
{
    tec_ += increment;
    if (tec_ >= 256) {
        bus_off_ = true;
        error_ = ErrorCode::BusOff;
    } else {
        error_ = ErrorCode::TxError;
    }
}

bool CanController::bus_off_recover(std::string *err)
{
    if (!bus_off_) {
        if (err) *err = "NOT_BUS_OFF";
        return false;
    }
    bus_off_ = false;
    tec_ = 0;
    rec_ = 0;
    error_ = ErrorCode::None;
    return true;
}

void CanController::reset()
{
    rx_.clear();
    filters_.clear();
    bus_off_ = false;
    tec_ = rec_ = 0;
    tx_frames_ = rx_frames_ = rx_overflow_ = 0;
    error_ = ErrorCode::None;
}

} // namespace autovsoc
