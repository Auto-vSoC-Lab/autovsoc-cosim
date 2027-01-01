#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace autovsoc {

struct BootStep {
    std::string name;
    std::vector<std::string> depends_on;
    std::function<bool()> action;
};

enum class BootState { Idle, Running, Complete, Failed };

inline const char *to_string(BootState s)
{
    switch (s) {
    case BootState::Idle: return "idle";
    case BootState::Running: return "running";
    case BootState::Complete: return "complete";
    case BootState::Failed: return "failed";
    }
    return "unknown";
}

// Configurable boot-sequence controller (Phase 7). No fixed vendor ordering;
// steps declare dependencies and actions. Detects missing/cyclic dependencies
// and action failures without reporting fake boot success.
class BootSequenceController {
public:
    bool add_step(const BootStep &step, std::string *err = nullptr);
    bool run(std::string *err = nullptr);
    void reset();
    BootState state() const { return state_; }
    const std::vector<std::string> &order() const { return order_; }
    const std::string &failed_step() const { return failed_step_; }

private:
    bool resolve(const std::string &name, std::vector<std::string> &stack,
                 std::vector<std::string> &out, std::string *err) const;

    std::map<std::string, BootStep> steps_;
    std::vector<std::string> order_;
    BootState state_ = BootState::Idle;
    std::string failed_step_;
};

} // namespace autovsoc
