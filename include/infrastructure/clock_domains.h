#pragma once

#include <cstddef>

namespace autovsoc {

struct ClockDomainConfig {
    const char *name;
    double period_ns;           // 0 = TBD (unknown real silicon value)
    bool simulation_estimate;
};

inline const ClockDomainConfig *clock_domains()
{
    static const ClockDomainConfig table[] = {
        {"isp_clk", 0.0, true},
        {"ldc_clk", 0.0, true},
        {"sip_clk", 0.0, true},
        {"soc_bus_clk", 0.0, true},
    };
    return table;
}

inline size_t clock_domain_count()
{
    return 4;
}

} // namespace autovsoc
