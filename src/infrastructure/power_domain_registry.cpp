#include "infrastructure/power_domain_registry.h"

namespace autovsoc {

PowerDomainRegistry::PowerDomainRegistry()
{
    add_domain("VDD");
    add_domain("VDD_NPU");
    add_domain("VDD_SAIL");
    add_domain("VDD_SCP");
}

bool PowerDomainRegistry::add_domain(const std::string &name, PowerState state,
                                     std::string *err)
{
    if (name.empty()) {
        if (err) {
            *err = "power domain name must be non-empty";
        }
        return false;
    }
    for (const PowerDomainEntry &e : domains_) {
        if (e.name == name) {
            if (err) {
                *err = "duplicate power domain " + name;
            }
            return false;
        }
    }
    domains_.push_back({name, state});
    return true;
}

bool PowerDomainRegistry::transition_allowed(PowerState from, PowerState to)
{
    if (from == to) {
        return true;
    }
    if (to == PowerState::Fault) {
        return true;
    }
    if (from == PowerState::Fault) {
        return false;
    }
    switch (from) {
    case PowerState::On:
        return to == PowerState::Off || to == PowerState::Retention ||
               to == PowerState::Transition;
    case PowerState::Off:
        return to == PowerState::Transition;
    case PowerState::Retention:
        return to == PowerState::On || to == PowerState::Off ||
               to == PowerState::Transition;
    case PowerState::Transition:
        return to == PowerState::On || to == PowerState::Off ||
               to == PowerState::Retention || to == PowerState::Fault;
    case PowerState::Fault:
        return false;
    }
    return false;
}

bool PowerDomainRegistry::set_state(const std::string &name, PowerState next,
                                    std::string *err)
{
    for (PowerDomainEntry &e : domains_) {
        if (e.name == name) {
            if (!transition_allowed(e.state, next)) {
                if (err) {
                    *err = "illegal power transition " + name + ": " +
                           to_string(e.state) + " -> " + to_string(next);
                }
                return false;
            }
            e.state = next;
            return true;
        }
    }
    if (err) {
        *err = "unknown power domain " + name;
    }
    return false;
}

bool PowerDomainRegistry::force_state(const std::string &name,
                                      PowerState state)
{
    for (PowerDomainEntry &e : domains_) {
        if (e.name == name) {
            e.state = state;
            return true;
        }
    }
    return false;
}

PowerState PowerDomainRegistry::state(const std::string &name) const
{
    for (const PowerDomainEntry &e : domains_) {
        if (e.name == name) {
            return e.state;
        }
    }
    return PowerState::Fault;
}

bool PowerDomainRegistry::has(const std::string &name) const
{
    for (const PowerDomainEntry &e : domains_) {
        if (e.name == name) {
            return true;
        }
    }
    return false;
}

} // namespace autovsoc
