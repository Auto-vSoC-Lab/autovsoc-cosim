#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace autovsoc {

struct ClockDomainEntry {
    std::string name;
    double period_ns = 0.0;
    bool simulation_estimate = true;
};

class ClockDomainRegistry {
public:
    ClockDomainRegistry();
    bool add_domain(const ClockDomainEntry &entry, std::string *err = nullptr);
    const ClockDomainEntry *find(const std::string &name) const;
    const std::vector<ClockDomainEntry> &domains() const
    {
        return domains_;
    }

private:
    std::vector<ClockDomainEntry> domains_;
};

} // namespace autovsoc
