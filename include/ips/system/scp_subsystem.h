#pragma once

#include <cstdint>
#include <string>

#include "infrastructure/clock_controller.h"
#include "infrastructure/global_timestamp.h"
#include "infrastructure/pll_model.h"
#include "infrastructure/power_controller.h"
#include "ips/safety/safety_monitor.h"
#include "ips/system/mhu.h"
#include "ips/system/pvt_sensor.h"
#include "ips/system/scp_sram.h"

namespace autovsoc {

// Reduced SCP subsystem (Phase 9): binds Phase 7 MHU/power/clock/PLL/timestamp
// services, bounded SCP SRAM and PVT event input; no duplicate infrastructure.
class ScpSubsystem {
public:
    ScpSubsystem(Mhu *mhu, PowerController *power, ClockController *clock,
                 PllModel *pll, GlobalTimestamp *timestamp,
                 SafetyMonitor *monitor = nullptr);

    bool configure_sram(uint32_t bytes, std::string *err = nullptr);
    bool boot(std::string *err = nullptr);
    bool power_down(std::string *err = nullptr);
    bool wake(std::string *err = nullptr);
    bool reset(std::string *err = nullptr);

    bool send_mhu(const std::string &to, uint32_t channel, uint32_t payload,
                  std::string *err = nullptr);
    bool receive_mhu(const std::string &from, uint32_t channel,
                     uint32_t *payload, std::string *err = nullptr);
    bool transaction_allowed(std::string *err = nullptr) const;
    bool read_rtc(uint64_t *ns) const;
    bool pll_locked() const;
    bool powered() const;
    bool booted() const { return booted_; }

    ScpSram &sram() { return sram_; }
    PvtSensor &pvt() { return pvt_; }

private:
    Mhu *mhu_;
    PowerController *power_;
    ClockController *clock_;
    PllModel *pll_;
    GlobalTimestamp *timestamp_;
    SafetyMonitor *monitor_;
    ScpSram sram_;
    PvtSensor pvt_;
    bool booted_ = false;
};

} // namespace autovsoc
