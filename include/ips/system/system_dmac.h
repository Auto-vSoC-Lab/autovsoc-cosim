#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "interconnect/dma_fabric.h"

namespace autovsoc {

// Reduced System DMAC (Phase 7): 4 channels (configurable up to 8), memory to
// memory via the shared 9-stage DmaFabric, StreamID propagation, explicit
// partial error, abort/reset and IRQ status/W1C. No scatter-gather initially.
class SystemDmac {
public:
    static constexpr uint32_t kDefaultChannels = 4;
    static constexpr uint32_t kMaxChannels = 8;

    enum class State { Idle, Busy, Done, Error, Aborted };

    struct ChannelConfig {
        bool enabled = false;
        uint32_t src_addr = 0;
        uint32_t dest_addr = 0;
        uint32_t length = 0;
        uint16_t stream_id = 0;
        uint16_t logical_master_id = 0;
    };

    struct ChannelStatus {
        State state = State::Idle;
        DmaError error = DmaError::Ok;
        uint64_t bytes_completed = 0;
        uint32_t bursts_completed = 0;
    };

    explicit SystemDmac(DmaFabric *fabric = nullptr,
                        uint32_t channels = kDefaultChannels);
    void set_fabric(DmaFabric *fabric) { fabric_ = fabric; }
    uint32_t channels() const { return static_cast<uint32_t>(channels_.size()); }

    bool configure_channel(uint32_t channel, const ChannelConfig &cfg,
                           std::string *err = nullptr);
    bool start_channel(uint32_t channel, std::string *err = nullptr);
    bool abort_channel(uint32_t channel, std::string *err = nullptr);
    const ChannelStatus &status(uint32_t channel) const;
    void reset();

    uint32_t irq_enable() const { return irq_enable_; }
    void set_irq_enable(uint32_t mask) { irq_enable_ = mask; }
    uint32_t irq_status() const { return irq_status_; }
    void clear_irq(uint32_t bits) { irq_status_ &= ~bits; }
    bool irq() const { return (irq_status_ & irq_enable_) != 0; }

    static const char *state_name(State s);

private:
    struct Channel {
        ChannelConfig cfg;
        ChannelStatus status;
        bool abort_requested = false;
    };
    bool valid_channel(uint32_t channel, std::string *err) const;

    DmaFabric *fabric_;
    std::vector<Channel> channels_;
    uint32_t irq_enable_ = 0;
    uint32_t irq_status_ = 0;
};

} // namespace autovsoc
