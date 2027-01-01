#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "common/dma_channel.h"
#include "infrastructure/clock_controller.h"
#include "infrastructure/power_domain_registry.h"
#include "interconnect/dma_fabric.h"

namespace autovsoc {

// Phase 7 power-domain controller (single owner of modeled power state).
// QEMU CPU HALT/RESET are never reported as power removal/retention here.
class PowerController {
public:
    static constexpr double kDefaultTransitionLatencyNs = 100.0;

    PowerController();

    bool exists(const std::string &domain) const { return registry_.has(domain); }
    bool request_state(const std::string &domain, PowerState next,
                       std::string *err = nullptr);
    void advance_ns(double dt);
    PowerState state(const std::string &domain) const;
    bool admit(const std::string &domain, std::string *err = nullptr) const;
    bool bind_master(uint16_t master_id, const std::string &domain,
                     std::string *err = nullptr);
    DmaError admit_dma(const struct DmaRequest &request) const;

    bool configure_retention_sram(const std::string &domain, bool keep,
                                  std::string *err = nullptr);
    bool retention_sram_intact(const std::string &domain) const;

    bool trigger_wakeup(const std::string &domain, std::string *err = nullptr);
    void record_illegal_access(const std::string &domain);
    uint32_t irq_status() const { return irq_status_; }
    void clear_irq(uint32_t bits = 0xffffffffu) { irq_status_ &= ~bits; }
    bool irq() const { return irq_status_ != 0; }
    double transition_latency_ns() const { return latency_ns_; }
    void set_transition_latency_ns(double ns)
    {
        if (ns >= 0.0) {
            latency_ns_ = ns;
        }
    }
    void reset();

private:
    struct Pending {
        bool active = false;
        PowerState target = PowerState::On;
        double remaining_ns = 0.0;
    };
    void complete_transition(const std::string &domain);

    PowerDomainRegistry registry_;
    std::map<std::string, Pending> pending_;
    std::map<std::string, bool> retention_keep_;
    std::map<std::string, bool> retention_intact_;
    std::map<uint16_t, std::string> master_domain_;
    uint32_t irq_status_ = 0;
    double latency_ns_ = kDefaultTransitionLatencyNs;
};

// Fabric stage-2 admission hook combining clock + power state.
class SystemDmaAdmission : public DmaFirewallHook {
public:
    SystemDmaAdmission(const ClockController *clocks,
                       const PowerController *powers)
        : clocks_(clocks), powers_(powers)
    {
    }

    DmaError check(const DmaRequest &request) override
    {
        if (clocks_) {
            DmaError ce = clocks_->admit_dma(request);
            if (ce != DmaError::Ok) {
                return ce;
            }
        }
        if (powers_) {
            return powers_->admit_dma(request);
        }
        return DmaError::Ok;
    }

private:
    const ClockController *clocks_;
    const PowerController *powers_;
};

} // namespace autovsoc
