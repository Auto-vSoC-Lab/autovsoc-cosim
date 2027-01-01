#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace autovsoc {

enum class PowerState { On, Retention, Off, Transition, Fault };

inline const char *to_string(PowerState s)
{
    switch (s) {
    case PowerState::On: return "on";
    case PowerState::Retention: return "retention";
    case PowerState::Off: return "off";
    case PowerState::Transition: return "transition";
    case PowerState::Fault: return "fault";
    }
    return "unknown";
}

struct PowerDomainEntry {
    std::string name;
    PowerState state = PowerState::On;
};

class PowerDomainRegistry {
public:
    PowerDomainRegistry();
    bool add_domain(const std::string &name, PowerState state = PowerState::On,
                    std::string *err = nullptr);
    bool set_state(const std::string &name, PowerState next,
                   std::string *err = nullptr);
    bool force_state(const std::string &name, PowerState state);
    PowerState state(const std::string &name) const;
    bool has(const std::string &name) const;
    static bool transition_allowed(PowerState from, PowerState to);
    const std::vector<PowerDomainEntry> &domains() const
    {
        return domains_;
    }

private:
    std::vector<PowerDomainEntry> domains_;
};

} // namespace autovsoc
