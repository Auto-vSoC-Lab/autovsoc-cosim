#pragma once

#include "ips/system/system_dmac.h"

namespace autovsoc {

// SAIL DMAC reduced wrapper around the Phase 7 SystemDmac; no duplicate DMAC
// implementation. Uses shared DmaFabric with logical master 12, StreamID 0x060.
class SafetyDmac : public SystemDmac {
public:
    static constexpr uint16_t kLogicalMaster = 12;
    static constexpr uint16_t kDefaultStream = 0x060;

    explicit SafetyDmac(DmaFabric *fabric = nullptr, uint32_t channels = 4)
        : SystemDmac(fabric, channels)
    {
    }

    bool configure_transfer(uint32_t channel, uint32_t src, uint32_t dest,
                            uint32_t length, std::string *err = nullptr)
    {
        ChannelConfig cfg;
        cfg.enabled = true;
        cfg.src_addr = src;
        cfg.dest_addr = dest;
        cfg.length = length;
        cfg.logical_master_id = kLogicalMaster;
        cfg.stream_id = kDefaultStream;
        return configure_channel(channel, cfg, err);
    }
};

} // namespace autovsoc
