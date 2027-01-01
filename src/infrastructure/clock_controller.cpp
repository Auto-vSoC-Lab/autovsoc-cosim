#include "infrastructure/clock_controller.h"

#include "interconnect/dma_fabric.h"

namespace autovsoc {

ClockController::ClockController()
{
    static const struct { const char *name; double period_ns; } defaults[] = {
        {"app_clk", 2.0}, {"video_clk", 4.0}, {"npu_clk", 2.0},
        {"disp_clk", 4.0}, {"safety_clk", 4.0}, {"scp_clk", 8.0},
        {"sec_clk", 8.0}, {"noc_clk", 2.0}, {"ddr_clk", 2.0},
    };
    for (const auto &d : defaults) {
        Domain dom;
        dom.name = d.name;
        dom.period_ns = d.period_ns;
        dom.enabled = true; // model default ON; PLL gating is explicit via attach_pll
        dom.idle = true;
        domains_.push_back(dom);
        names_.push_back(d.name);
    }
}

bool ClockController::exists(const std::string &name) const
{
    return index_of(name) >= 0;
}

int ClockController::index_of(const std::string &name) const
{
    for (uint32_t i = 0; i < names_.size(); ++i) {
        if (names_[i] == name) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

bool ClockController::configure_domain(const std::string &name,
                                       double period_ns, std::string *err)
{
    if (name.empty() || period_ns <= 0.0) {
        if (err) {
            *err = "invalid clock domain configuration";
        }
        return false;
    }
    int idx = index_of(name);
    if (idx < 0) {
        if (names_.size() >= kDomainCount) {
            if (err) {
                *err = "clock domain limit exceeded";
            }
            return false;
        }
        Domain dom;
        dom.name = name;
        dom.period_ns = period_ns;
        dom.enabled = true;
        dom.idle = true;
        domains_.push_back(dom);
        names_.push_back(name);
        return true;
    }
    domains_[idx].period_ns = period_ns;
    return true;
}

bool ClockController::set_enabled(const std::string &name, bool enabled,
                                  std::string *err)
{
    int idx = index_of(name);
    if (idx < 0) {
        if (err) {
            *err = "unknown clock domain " + name;
        }
        return false;
    }
    Domain &d = domains_[idx];
    if (enabled) {
        if (pll_ && pll_->state() != PllState::Locked) {
            if (err) {
                *err = "PLL not locked";
            }
            return false;
        }
        d.enabled = true;
        return true;
    }
    // Clock-off defers while busy; only allowed at a safe/idle boundary.
    if (!d.idle) {
        if (err) {
            *err = "clock domain busy; clock-off deferred";
        }
        return false;
    }
    d.enabled = false;
    return true;
}

bool ClockController::request_frequency(const std::string &name,
                                        double period_ns, std::string *err)
{
    int idx = index_of(name);
    if (idx < 0 || period_ns <= 0.0) {
        if (err) {
            *err = "invalid clock frequency request";
        }
        return false;
    }
    Domain &d = domains_[idx];
    if (!d.idle) {
        d.pending_change = true;
        d.pending_period_ns = period_ns;
        return true;
    }
    d.period_ns = period_ns;
    return true;
}

void ClockController::set_idle(const std::string &name, bool idle)
{
    int idx = index_of(name);
    if (idx < 0) {
        return;
    }
    Domain &d = domains_[idx];
    d.idle = idle;
    if (idle && d.pending_change) {
        d.period_ns = d.pending_period_ns;
        d.pending_change = false;
    }
}

bool ClockController::is_idle(const std::string &name) const
{
    int idx = index_of(name);
    return idx >= 0 && domains_[idx].idle;
}

ClockState ClockController::state(const std::string &name) const
{
    int idx = index_of(name);
    if (idx < 0) {
        return ClockState::Off;
    }
    const Domain &d = domains_[idx];
    if (d.pending_change) {
        return ClockState::ChangePending;
    }
    return d.enabled ? ClockState::On : ClockState::Off;
}

bool ClockController::is_enabled(const std::string &name) const
{
    int idx = index_of(name);
    return idx >= 0 && domains_[idx].enabled;
}

double ClockController::period_ns(const std::string &name) const
{
    int idx = index_of(name);
    return idx >= 0 ? domains_[idx].period_ns : 0.0;
}

bool ClockController::admit(const std::string &name, std::string *err) const
{
    int idx = index_of(name);
    if (idx < 0 || !domains_[idx].enabled) {
        if (err) {
            *err = "CLOCK_OFF";
        }
        return false;
    }
    return true;
}

bool ClockController::bind_ip(const std::string &ip,
                              const std::string &domain, std::string *err)
{
    int idx = index_of(domain);
    if (ip.empty() || idx < 0) {
        if (err) {
            *err = "invalid IP/clock domain binding";
        }
        return false;
    }
    ip_domain_[ip] = static_cast<uint32_t>(idx);
    return true;
}

bool ClockController::admit_ip(const std::string &ip, std::string *err) const
{
    auto it = ip_domain_.find(ip);
    if (it == ip_domain_.end()) {
        if (err) {
            *err = "IP not bound to clock domain";
        }
        return false;
    }
    return admit(names_[it->second], err);
}

bool ClockController::bind_master(uint16_t master_id,
                                  const std::string &domain, std::string *err)
{
    int idx = index_of(domain);
    if (idx < 0) {
        if (err) {
            *err = "unknown clock domain " + domain;
        }
        return false;
    }
    master_domain_[master_id] = static_cast<uint32_t>(idx);
    return true;
}

DmaError ClockController::admit_dma(const DmaRequest &request) const
{
    auto it = master_domain_.find(request.attributes.logical_master_id);
    if (it == master_domain_.end()) {
        return DmaError::Ok;
    }
    return domains_[it->second].enabled ? DmaError::Ok : DmaError::ClockOff;
}

void ClockController::reset()
{
    for (Domain &d : domains_) {
        d.enabled = true;
        d.idle = true;
        d.pending_change = false;
        d.pending_period_ns = 0.0;
    }
}

} // namespace autovsoc
