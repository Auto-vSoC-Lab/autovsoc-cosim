#pragma once
#include <systemc>
#include <cstdint>
#include <cstddef>
#include "ips/sip/engines/engine_result.h"
#include "ips/sip/engines/crypto_engine.h"

namespace autovsoc {

// AES accelerator engine model: CTR encrypt/decrypt and CMAC.
struct AesEngine : sc_core::sc_module {
    sc_core::sc_time block_latency;

    explicit AesEngine(sc_core::sc_module_name nm,
                       sc_core::sc_time bl = sc_core::sc_time(16, sc_core::SC_NS))
        : sc_core::sc_module(nm), block_latency(bl) {}

    EngineResult ctr(const uint8_t *key, size_t klen, const uint8_t iv[16],
                     const uint8_t *in, uint8_t *out, size_t len)
    {
        EngineResult r;
        r.ok = CryptoEngine::aes_ctr(key, klen, iv, in, out, len);
        r.latency = block_latency * (unsigned)((len + 15) / 16 + 1);
        return r;
    }

    EngineResult cmac(const uint8_t *key, size_t klen,
                      const uint8_t *msg, size_t len, uint8_t out[16])
    {
        EngineResult r;
        r.ok = CryptoEngine::aes_cmac(key, klen, msg, len, out);
        r.latency = block_latency * (unsigned)((len + 15) / 16 + 1);
        return r;
    }
};

} // namespace autovsoc
