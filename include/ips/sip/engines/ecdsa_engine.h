#pragma once
#include <systemc>
#include <cstdint>
#include <cstddef>
#include "ips/sip/engines/engine_result.h"
#include "ips/sip/engines/crypto_engine.h"

namespace autovsoc {

// ECDSA P-256 verify engine model (vetted OpenSSL primitive inside).
struct EcdsaEngine : sc_core::sc_module {
    sc_core::sc_time verify_latency;

    explicit EcdsaEngine(sc_core::sc_module_name nm,
                         sc_core::sc_time lat = sc_core::sc_time(200, sc_core::SC_NS))
        : sc_core::sc_module(nm), verify_latency(lat) {}

    bool supported() const { return CryptoEngine::ecdsa_supported(); }

    EngineResult verify(const uint8_t pub64[64], const uint8_t digest[32],
                        const uint8_t sig64[64])
    {
        EngineResult r;
        r.ok = CryptoEngine::ecdsa_p256_verify(pub64, digest, sig64);
        r.latency = verify_latency;
        return r;
    }
};

} // namespace autovsoc
