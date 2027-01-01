#include "ips/safety/safety_monitor.h"

namespace autovsoc {

bool SafetyMonitor::register_source(uint32_t source_id, const std::string &name,
                                    std::string *err)
{
    if (name.empty() || sources_.count(source_id)) {
        if (err) *err = "invalid/duplicate safety source";
        return false;
    }
    sources_[source_id] = Source{name, SafetySeverity::Warning,
                                 SafetyReaction::Irq};
    return true;
}

bool SafetyMonitor::has_source(uint32_t source_id) const
{
    return sources_.count(source_id) != 0;
}

bool SafetyMonitor::configure_policy(uint32_t source_id,
                                     SafetySeverity severity,
                                     SafetyReaction reaction, std::string *err)
{
    auto it = sources_.find(source_id);
    if (it == sources_.end()) {
        if (err) *err = "unknown safety source";
        return false;
    }
    if (static_cast<uint32_t>(severity) > 2 ||
        static_cast<uint32_t>(reaction) > 4) {
        if (err) *err = "invalid safety policy";
        return false;
    }
    it->second.severity = severity;
    it->second.reaction = reaction;
    return true;
}

bool SafetyMonitor::report_event(uint32_t source_id, SafetySeverity severity,
                                 const std::string &domain, uint64_t time_ns,
                                 const std::string &description,
                                 std::string *err)
{
    auto it = sources_.find(source_id);
    if (it == sources_.end()) {
        if (err) *err = "unregistered safety source";
        return false;
    }
    SafetyEvent ev;
    ev.source_id = source_id;
    ev.severity = severity;
    ev.time_ns = time_ns;
    ev.domain = domain;
    ev.reaction = it->second.reaction;
    ev.description = description;
    event_count_++;
    if (log_.size() >= kMaxLog) {
        log_.pop_front();
        overflow_count_++;
    }
    log_.push_back(ev);
    if (severity >= SafetySeverity::Warning ||
        ev.reaction != SafetyReaction::LogOnly) {
        fault_latched_ = true;
        last_reaction_ = ev.reaction;
        if (ev.reaction == SafetyReaction::Irq) {
            irq_latched_ = true;
        }
    }
    if (on_reaction) {
        on_reaction(ev);
    }
    return true;
}

bool SafetyMonitor::report_critical(uint32_t source_id,
                                    const std::string &domain, uint64_t time_ns,
                                    const std::string &description,
                                    std::string *err)
{
    return report_event(source_id, SafetySeverity::Critical, domain, time_ns,
                        description, err);
}

bool SafetyMonitor::ack_clear()
{
    fault_latched_ = false;
    irq_latched_ = false;
    last_reaction_ = SafetyReaction::LogOnly;
    return true;
}

void SafetyMonitor::reset()
{
    log_.clear();
    event_count_ = 0;
    overflow_count_ = 0;
    fault_latched_ = false;
    irq_latched_ = false;
    last_reaction_ = SafetyReaction::LogOnly;
}

} // namespace autovsoc
