#pragma once

#include "ips/system/system_dmac.h"

namespace autovsoc {

// IO-DMAC reduced wrapper over Phase 7 SystemDmac (no duplicate DMAC), using
// shared fabric logical master 8 / StreamID 0x0b0.
class IoDmac : public SystemDmac {
public:
    static constexpr uint16_t kLogicalMaster = 8;
    static constexpr uint16_t kDefaultStream = 0x0b0;

    explicit IoDmac(DmaFabric *fabric = nullptr, uint32_t channels = 4)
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
