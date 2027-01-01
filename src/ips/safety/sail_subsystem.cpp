#include "ips/safety/sail_subsystem.h"

namespace autovsoc {

bool SailAbstractPeer::connect(Bus bus)
{
    (bus == Bus::Can ? can_ : eth_).up = true;
    return true;
}

bool SailAbstractPeer::disconnect(Bus bus)
{
    (bus == Bus::Can ? can_ : eth_).up = false;
    return true;
}

bool SailAbstractPeer::is_up(Bus bus) const
{
    return (bus == Bus::Can ? can_ : eth_).up;
}

bool SailAbstractPeer::send(const Frame &frame, std::string *err)
{
    BusState &s = frame.bus == Bus::Can ? can_ : eth_;
    if (!s.up) {
        if (err) *err = "PEER_LINK_DOWN";
        return false;
    }
    s.tx++;
    // Abstract in-model loopback/peer delivery; the peer model receives it.
    s.rx.push_back(frame);
    return true;
}

bool SailAbstractPeer::receive(Bus bus, Frame &out, std::string *err)
{
    BusState &s = bus == Bus::Can ? can_ : eth_;
    if (s.rx.empty()) {
        if (err) *err = "PEER_EMPTY";
        return false;
    }
    out = s.rx.front();
    s.rx.pop_front();
    s.rx_count++;
    return true;
}

void SailAbstractPeer::inject_rx(const Frame &frame)
{
    BusState &s = frame.bus == Bus::Can ? can_ : eth_;
    s.rx.push_front(frame);
}

uint32_t SailAbstractPeer::tx_count(Bus bus) const
{
    return (bus == Bus::Can ? can_ : eth_).tx;
}

uint32_t SailAbstractPeer::rx_count(Bus bus) const
{
    return (bus == Bus::Can ? can_ : eth_).rx_count;
}

void SailAbstractPeer::reset()
{
    can_ = BusState{};
    eth_ = BusState{};
}

SailSubsystem::SailSubsystem(Mhu *mhu, PowerController *power,
                             SafetyMonitor *monitor)
    : mhu_(mhu), power_(power), monitor_(monitor)
{
    dcls_.configure(8, 256, DclsReaction::Irq, nullptr);
}

bool SailSubsystem::configure_sram(uint32_t bytes, std::string *err)
{
    if (bytes == 0 || bytes > SafetySram::kDefaultBytes) {
        if (err) *err = "invalid SAIL SRAM size";
        return false;
    }
    sram_ = SafetySram(bytes);
    return true;
}

bool SailSubsystem::boot(std::string *err)
{
    if (!power_ || !power_->admit("VDD_SAIL", err)) {
        return false;
    }
    powered_ = true;
    booted_ = true;
    if (mhu_) {
        mhu_->configure_endpoint("SAIL");
    }
    return true;
}

bool SailSubsystem::power_off(std::string *err)
{
    if (!power_ || !power_->request_state("VDD_SAIL", PowerState::Off, err)) {
        return false;
    }
    powered_ = false;
    return true;
}

bool SailSubsystem::wake(std::string *err)
{
    if (!power_ || !power_->trigger_wakeup("VDD_SAIL", err)) {
        return false;
    }
    powered_ = true;
    return true;
}

bool SailSubsystem::reset(std::string *err)
{
    (void)err;
    dcls_.clear_ack();
    sram_.reset();
    peer_.reset();
    if (mhu_) {
        mhu_->reset_endpoint("SAIL");
    }
    booted_ = false;
    return true;
}

} // namespace autovsoc
