#pragma once
#include <systemc>

namespace autovsoc {

struct EngineResult {
    bool ok = false;
    sc_core::sc_time latency{0, sc_core::SC_NS};
};

} // namespace autovsoc
