#pragma once
#include <systemc>
#include <cstdint>
#include <cstddef>
#include "engine_result.h"
#include "crypto_engine.h"

namespace autovsoc {

// SHA-256 accelerator engine model (vetted OpenSSL primitive inside).
// block_latency is a modelling assumption, not silicon timing.
struct ShaEngine : sc_core::sc_module {
    sc_core::sc_time block_latency;

    explicit ShaEngine(sc_core::sc_module_name nm,
                       sc_core::sc_time bl = sc_core::sc_time(8, sc_core::SC_NS))
        : sc_core::sc_module(nm), block_latency(bl) {}

    EngineResult compute(const uint8_t *msg, size_t len, uint8_t out[32])
    {
        EngineResult r;
        r.ok = CryptoEngine::sha256(msg, len, out);
        r.latency = block_latency * (unsigned)((len + 63) / 64 + 1);
        return r;
    }
};

} // namespace autovsoc
