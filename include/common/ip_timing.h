#pragma once

#include <systemc>
#include <cstdint>

namespace autovsoc {

enum class SimProfile {
    Functional,
    Timed
};

// All values are simulation-model estimates (TBD for real hardware), never
// silicon rates. Zero values = zero modeled delay (Functional profile).
struct TimingParams {
    double setup_ns = 0;
    double dma_fixed_ns = 0;
    double dma_bytes_per_sec = 0;
    double process_work_units_per_sec = 0;
    double completion_ns = 0;
    double reg_access_ns = 0;
    // Internal Key Vault write latency for LOAD_KEY (not a DMA transfer).
    double key_vault_write_ns = 0;
};

inline sc_core::sc_time ns_delay(double ns)
{
    if (ns <= 0) {
        return sc_core::SC_ZERO_TIME;
    }
    return sc_core::sc_time(ns, sc_core::SC_NS);
}

// T_dma = T_fixed_overhead + bytes / bytes_per_sec. A zero-byte transfer is
// not a DMA transaction and incurs no fixed overhead or transfer latency.
inline sc_core::sc_time dma_delay(uint64_t bytes, const TimingParams &p)
{
    if (bytes == 0) {
        return sc_core::SC_ZERO_TIME;
    }
    double ns = p.dma_fixed_ns;
    if (p.dma_bytes_per_sec > 0) {
        ns += static_cast<double>(bytes) * 1e9 / p.dma_bytes_per_sec;
    }
    return ns_delay(ns);
}

// T_stage = work_units / work_units_per_sec
inline sc_core::sc_time stage_delay(double work_units, const TimingParams &p)
{
    double ns = 0;
    if (p.process_work_units_per_sec > 0) {
        ns = work_units * 1e9 / p.process_work_units_per_sec;
    }
    return ns_delay(ns);
}

} // namespace autovsoc
