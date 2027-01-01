#pragma once

#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <string>

namespace autovsoc {

enum class SafetySeverity : uint32_t { Info = 0, Warning = 1, Critical = 2 };

enum class SafetyReaction : uint32_t {
    LogOnly = 0,
    Irq = 1,
    IsolateSubsystem = 2,
    SubsystemReset = 3,
    SafeState = 4,
};

inline const char *to_string(SafetySeverity s)
{
    switch (s) {
    case SafetySeverity::Info: return "INFO";
    case SafetySeverity::Warning: return "WARNING";
    case SafetySeverity::Critical: return "CRITICAL";
    }
    return "UNKNOWN";
}

inline const char *to_string(SafetyReaction r)
{
    switch (r) {
    case SafetyReaction::LogOnly: return "LOG_ONLY";
    case SafetyReaction::Irq: return "IRQ";
    case SafetyReaction::IsolateSubsystem: return "ISOLATE_SUBSYSTEM";
    case SafetyReaction::SubsystemReset: return "SUBSYSTEM_RESET";
    case SafetyReaction::SafeState: return "SAFE_STATE";
    }
    return "UNKNOWN";
}

struct SafetyEvent {
    uint32_t source_id = 0;
    SafetySeverity severity = SafetySeverity::Info;
    uint64_t time_ns = 0;
    std::string domain;
    SafetyReaction reaction = SafetyReaction::LogOnly;
    std::string description;
};

// Central Safety Monitor (Phase 9): registered source IDs, severity/reaction
// policy, bounded event log, fault latch/persistence, IRQ and reaction hooks.
class SafetyMonitor {
public:
    static constexpr uint32_t kMaxLog = 64;

    bool register_source(uint32_t source_id, const std::string &name,
                         std::string *err = nullptr);
    bool has_source(uint32_t source_id) const;
    bool configure_policy(uint32_t source_id, SafetySeverity severity,
                          SafetyReaction reaction, std::string *err = nullptr);
    bool report_event(uint32_t source_id, SafetySeverity severity,
                      const std::string &domain, uint64_t time_ns,
                      const std::string &description, std::string *err = nullptr);
    bool report_critical(uint32_t source_id, const std::string &domain,
                         uint64_t time_ns, const std::string &description,
                         std::string *err = nullptr);

    bool irq() const { return irq_latched_; }
    bool fault_latched() const { return fault_latched_; }
    uint32_t event_count() const { return event_count_; }
    uint32_t overflow_count() const { return overflow_count_; }
    const std::deque<SafetyEvent> &log() const { return log_; }
    SafetyReaction last_reaction() const { return last_reaction_; }
    bool ack_clear();
    void reset();

    std::function<void(const SafetyEvent &)> on_reaction;

private:
    struct Source {
        std::string name;
        SafetySeverity severity = SafetySeverity::Warning;
        SafetyReaction reaction = SafetyReaction::Irq;
    };
    std::map<uint32_t, Source> sources_;
    std::deque<SafetyEvent> log_;
    uint32_t event_count_ = 0;
    uint32_t overflow_count_ = 0;
    bool fault_latched_ = false;
    bool irq_latched_ = false;
    SafetyReaction last_reaction_ = SafetyReaction::LogOnly;
    std::string safe_state_domain_;
};

} // namespace autovsoc
