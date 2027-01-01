#pragma once

#include <cstdint>
#include <deque>
#include <string>
#include <vector>

#include "infrastructure/power_controller.h"
#include "ips/safety/dcls.h"
#include "ips/safety/safety_dmac.h"
#include "ips/safety/safety_monitor.h"
#include "ips/safety/safety_sram.h"
#include "ips/system/mhu.h"

namespace autovsoc {

// Abstract CAN/Ethernet peer/transport interface owned by SAIL (Phase 9).
// Independent of Phase 10; Phase 10 may later supply a concrete peer.
class SailAbstractPeer {
public:
    enum class Bus { Can, Ethernet };
    struct Frame {
        Bus bus = Bus::Can;
        uint32_t id = 0;
        std::vector<uint8_t> payload;
    };

    bool connect(Bus bus);
    bool disconnect(Bus bus);
    bool is_up(Bus bus) const;
    bool send(const Frame &frame, std::string *err = nullptr);
    bool receive(Bus bus, Frame &out, std::string *err = nullptr);
    void inject_rx(const Frame &frame);
    uint32_t tx_count(Bus bus) const;
    uint32_t rx_count(Bus bus) const;
    void reset();

private:
    struct BusState {
        bool up = false;
        std::deque<Frame> rx;
        uint32_t tx = 0;
        uint32_t rx_count = 0;
    };
    BusState can_;
    BusState eth_;
};

// Reduced SAIL subsystem (Phase 9): binds Phase 7 MHU/power/clock/reset/timestamp
// services, DCLS Level 1 comparator, Safety Monitor, bounded SRAM/DMAC and
// abstract CAN/Ethernet transport. DCLS Level 2 remains gated/unsupported.
class SailSubsystem {
public:
    SailSubsystem(Mhu *mhu, PowerController *power, SafetyMonitor *monitor);

    bool configure_sram(uint32_t bytes, std::string *err = nullptr);
    bool boot(std::string *err = nullptr);
    bool power_off(std::string *err = nullptr);
    bool wake(std::string *err = nullptr);
    bool reset(std::string *err = nullptr);

    Dcls &dcls() { return dcls_; }
    SafetyMonitor *monitor() { return monitor_; }
    SafetySram &sram() { return sram_; }
    SafetyDmac &dmac() { return dmac_; }
    SailAbstractPeer &peer() { return peer_; }
    bool powered() const { return powered_; }
    bool booted() const { return booted_; }
    uint32_t level2_status() const { return 0; } // gated/unsupported
    const char *criticality() const { return "SAIL_DOMAIN"; }

    void set_dmac_fabric(DmaFabric *fabric) { dmac_.set_fabric(fabric); }

private:
    Mhu *mhu_;
    PowerController *power_;
    SafetyMonitor *monitor_;
    Dcls dcls_;
    SafetySram sram_;
    SafetyDmac dmac_;
    SailAbstractPeer peer_;
    bool powered_ = false;
    bool booted_ = false;
};

} // namespace autovsoc
