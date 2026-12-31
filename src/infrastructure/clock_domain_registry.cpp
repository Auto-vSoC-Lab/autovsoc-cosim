#include "infrastructure/clock_domain_registry.h"

namespace autovsoc {

ClockDomainRegistry::ClockDomainRegistry()
{
    static const char *names[] = {
        "app_clk", "video_clk", "npu_clk", "disp_clk", "safety_clk",
        "scp_clk", "sec_clk", "noc_clk", "ddr_clk",
    };
    for (const char *name : names) {
        ClockDomainEntry e;
        e.name = name;
        add_domain(e);
    }
}

bool ClockDomainRegistry::add_domain(const ClockDomainEntry &entry,
                                     std::string *err)
{
    if (entry.name.empty()) {
        if (err) {
            *err = "clock domain name must be non-empty";
        }
        return false;
    }
    if (entry.period_ns < 0.0) {
        if (err) {
            *err = "clock period must be non-negative";
        }
        return false;
    }
    for (const ClockDomainEntry &e : domains_) {
        if (e.name == entry.name) {
            if (err) {
                *err = "duplicate clock domain " + entry.name;
            }
            return false;
        }
    }
    domains_.push_back(entry);
    return true;
}

const ClockDomainEntry *ClockDomainRegistry::find(const std::string &name) const
{
    for (const ClockDomainEntry &e : domains_) {
        if (e.name == name) {
            return &e;
        }
    }
    return nullptr;
}

} // namespace autovsoc
