#include "ips/system/system_dmac.h"

#include <memory>

namespace autovsoc {

const char *SystemDmac::state_name(State s)
{
    switch (s) {
    case State::Idle: return "IDLE";
    case State::Busy: return "BUSY";
    case State::Done: return "DONE";
    case State::Error: return "ERROR";
    case State::Aborted: return "ABORTED";
    }
    return "UNKNOWN";
}

SystemDmac::SystemDmac(DmaFabric *fabric, uint32_t channels)
    : fabric_(fabric)
{
    if (channels == 0 || channels > kMaxChannels) {
        channels = kDefaultChannels;
    }
    channels_.resize(channels);
}

bool SystemDmac::valid_channel(uint32_t channel, std::string *err) const
{
    if (channel >= channels_.size()) {
        if (err) {
            *err = "invalid System DMAC channel";
        }
        return false;
    }
    return true;
}

bool SystemDmac::configure_channel(uint32_t channel, const ChannelConfig &cfg,
                                   std::string *err)
{
    if (!valid_channel(channel, err)) {
        return false;
    }
    if (!cfg.enabled || cfg.length == 0 || cfg.length > (1u << 20) ||
        static_cast<uint64_t>(cfg.src_addr) + cfg.length > 0x100000000ULL ||
        static_cast<uint64_t>(cfg.dest_addr) + cfg.length > 0x100000000ULL) {
        if (err) {
            *err = "invalid System DMAC channel configuration";
        }
        return false;
    }
    Channel &c = channels_[channel];
    c.cfg = cfg;
    c.status = ChannelStatus{};
    c.abort_requested = false;
    return true;
}

bool SystemDmac::start_channel(uint32_t channel, std::string *err)
{
    if (!valid_channel(channel, err)) {
        return false;
    }
    Channel &c = channels_[channel];
    if (!c.cfg.enabled || c.cfg.length == 0) {
        if (err) {
            *err = "System DMAC channel not configured";
        }
        return false;
    }
    if (c.abort_requested) {
        c.abort_requested = false;
        c.status.state = State::Aborted;
        c.status.error = DmaError::ConfigError;
        c.status.bytes_completed = 0;
        return false;
    }
    if (!fabric_) {
        if (err) {
            *err = "System DMAC has no fabric";
        }
        c.status.state = State::Error;
        c.status.error = DmaError::ConfigError;
        irq_status_ |= (1u << channel);
        return false;
    }
    c.status = ChannelStatus{};
    c.status.state = State::Busy;

    DmaPayloadHandle payload =
        std::make_shared<DmaPayload>(c.cfg.length, uint8_t{0});
    DmaRequest rd;
    rd.command = DmaCommand::Read;
    rd.address = c.cfg.src_addr;
    rd.length = c.cfg.length;
    rd.payload = payload;
    rd.payload_offset = 0;
    rd.request_id = channel + 1;
    rd.attributes.logical_master_id = c.cfg.logical_master_id;
    rd.attributes.requester_id = c.cfg.logical_master_id;
    rd.attributes.stream_id = c.cfg.stream_id;
    rd.attributes.access_type = DmaAccessType::Read;
    rd.attributes.security = SecurityState::NonSecure;
    rd.attributes.privilege = PrivilegeLevel::Privileged;
    DmaFabricResult rres = fabric_->submit(rd);
    if (!rres.ok() || rres.bytes_completed != c.cfg.length) {
        c.status.state = State::Error;
        c.status.error = rres.error != DmaError::Ok
            ? rres.error : DmaError::BusError;
        c.status.bytes_completed = 0;
        c.status.bursts_completed = 0;
        irq_status_ |= (1u << channel);
        if (err) {
            *err = "System DMAC source read error";
        }
        return false;
    }

    DmaRequest wr = rd;
    wr.command = DmaCommand::Write;
    wr.address = c.cfg.dest_addr;
    wr.attributes.access_type = DmaAccessType::Write;
    wr.request_id = channel + 1;
    DmaFabricResult wres = fabric_->submit(wr);
    c.status.error = wres.error;
    c.status.bytes_completed = wres.bytes_completed;
    c.status.bursts_completed = wres.bursts_completed;
    if (!wres.ok() || wres.bytes_completed != c.cfg.length) {
        c.status.state = State::Error;
        if (c.status.error == DmaError::Ok) {
            c.status.error = DmaError::BusError;
        }
        irq_status_ |= (1u << channel);
        if (err) {
            *err = "System DMAC destination write error";
        }
        return false;
    }
    c.status.state = State::Done;
    c.status.error = DmaError::Ok;
    irq_status_ |= (1u << channel);
    return true;
}

bool SystemDmac::abort_channel(uint32_t channel, std::string *err)
{
    if (!valid_channel(channel, err)) {
        return false;
    }
    Channel &c = channels_[channel];
    if (c.status.state == State::Busy) {
        c.status.state = State::Aborted;
        c.status.error = DmaError::ConfigError;
        irq_status_ |= (1u << channel);
        return true;
    }
    c.abort_requested = true;
    c.status.state = State::Aborted;
    c.status.error = DmaError::ConfigError;
    c.status.bytes_completed = 0;
    return true;
}

const SystemDmac::ChannelStatus &SystemDmac::status(uint32_t channel) const
{
    static const ChannelStatus invalid{};
    if (channel >= channels_.size()) {
        return invalid;
    }
    return channels_[channel].status;
}

void SystemDmac::reset()
{
    for (Channel &c : channels_) {
        c.cfg = ChannelConfig{};
        c.status = ChannelStatus{};
        c.abort_requested = false;
    }
    irq_enable_ = 0;
    irq_status_ = 0;
}

} // namespace autovsoc
