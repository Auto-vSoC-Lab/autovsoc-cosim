#include "infrastructure/power_controller.h"

#include "interconnect/dma_fabric.h"

namespace autovsoc {

PowerController::PowerController()
{
    const char *domains[] = {"VDD", "VDD_NPU", "VDD_SAIL", "VDD_SCP"};
    for (const char *d : domains) {
        retention_keep_[d] = false;
        retention_intact_[d] = true;
    }
}

bool PowerController::request_state(const std::string &domain,
                                    PowerState next, std::string *err)
{
    if (!registry_.has(domain)) {
        if (err) {
            *err = "unknown power domain " + domain;
        }
        return false;
    }
    const PowerState cur = registry_.state(domain);
    if (cur == next) {
        return true;
    }
    if (next == PowerState::Transition || next == PowerState::Fault) {
        if (err) {
            *err = "invalid requested power target";
        }
        return false;
    }
    bool allowed = false;
    if (cur == PowerState::On) {
        allowed = next == PowerState::Off || next == PowerState::Retention;
    } else if (cur == PowerState::Off) {
        allowed = next == PowerState::On;
    } else if (cur == PowerState::Retention) {
        allowed = next == PowerState::On || next == PowerState::Off;
    }
    if (!allowed) {
        if (err) {
            *err = "illegal power transition " + domain + ": " +
                   to_string(cur) + " -> " + to_string(next);
        }
        return false;
    }
    // Move through explicit TRANSITION state with model latency.
    registry_.set_state(domain, PowerState::Transition, nullptr);
    Pending &p = pending_[domain];
    p.active = true;
    p.target = next;
    p.remaining_ns = latency_ns_;
    if (latency_ns_ == 0.0) {
        complete_transition(domain);
    }
    return true;
}

void PowerController::complete_transition(const std::string &domain)
{
    auto it = pending_.find(domain);
    if (it == pending_.end() || !it->second.active) {
        return;
    }
    const PowerState target = it->second.target;
    it->second.active = false;
    it->second.remaining_ns = 0.0;
    registry_.set_state(domain, target, nullptr);
    if (target == PowerState::Off) {
        retention_intact_[domain] = false;
    } else if (target == PowerState::Retention) {
        retention_intact_[domain] =
            retention_intact_[domain] &&
            retention_keep_.count(domain) && retention_keep_[domain];
    }
    // On preserves the current SRAM validity (an Off transition already lost it).
}

void PowerController::advance_ns(double dt)
{
    if (dt <= 0.0) {
        return;
    }
    for (auto &kv : pending_) {
        Pending &p = kv.second;
        if (!p.active) {
            continue;
        }
        p.remaining_ns -= dt;
        if (p.remaining_ns <= 0.0) {
            complete_transition(kv.first);
        }
    }
}

PowerState PowerController::state(const std::string &domain) const
{
    return registry_.state(domain);
}

bool PowerController::admit(const std::string &domain, std::string *err) const
{
    const PowerState s = registry_.state(domain);
    if (s == PowerState::On) {
        return true;
    }
    if (err) {
        *err = s == PowerState::Off
            ? "POWER_OFF"
            : s == PowerState::Transition
                ? "POWER_TRANSITION"
                : s == PowerState::Retention
                    ? "POWER_RETENTION"
                    : "POWER_FAULT";
    }
    return false;
}

bool PowerController::bind_master(uint16_t master_id,
                                  const std::string &domain, std::string *err)
{
    if (!registry_.has(domain)) {
        if (err) {
            *err = "unknown power domain " + domain;
        }
        return false;
    }
    master_domain_[master_id] = domain;
    return true;
}

DmaError PowerController::admit_dma(const DmaRequest &request) const
{
    auto it = master_domain_.find(request.attributes.logical_master_id);
    if (it == master_domain_.end()) {
        return DmaError::Ok;
    }
    return registry_.state(it->second) == PowerState::On
        ? DmaError::Ok : DmaError::PowerOff;
}

bool PowerController::configure_retention_sram(const std::string &domain,
                                               bool keep, std::string *err)
{
    if (!registry_.has(domain)) {
        if (err) {
            *err = "unknown power domain " + domain;
        }
        return false;
    }
    retention_keep_[domain] = keep;
    return true;
}

bool PowerController::retention_sram_intact(const std::string &domain) const
{
    auto it = retention_intact_.find(domain);
    return it != retention_intact_.end() && it->second;
}

bool PowerController::trigger_wakeup(const std::string &domain,
                                     std::string *err)
{
    const PowerState s = registry_.state(domain);
    if (s == PowerState::On) {
        return true;
    }
    return request_state(domain, PowerState::On, err);
}

void PowerController::record_illegal_access(const std::string &domain)
{
    if (!registry_.has(domain)) {
        return;
    }
    registry_.set_state(domain, PowerState::Fault, nullptr);
    const char *names[] = {"VDD", "VDD_NPU", "VDD_SAIL", "VDD_SCP"};
    for (uint32_t i = 0; i < 4; ++i) {
        if (domain == names[i]) {
            irq_status_ |= (1u << i);
        }
    }
}

void PowerController::reset()
{
    const char *names[] = {"VDD", "VDD_NPU", "VDD_SAIL", "VDD_SCP"};
    pending_.clear();
    irq_status_ = 0;
    for (const char *n : names) {
        registry_.force_state(n, PowerState::On);
        retention_intact_[n] = true;
    }
}

} // namespace autovsoc
