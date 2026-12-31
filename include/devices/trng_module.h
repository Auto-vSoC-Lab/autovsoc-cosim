#pragma once
#include <systemc>
#include <cstdint>
#include "ips/sip/engines/crypto_engine.h"

namespace autovsoc {

// TRNG model with deterministic test mode (repeatable, non-production).
struct TrngModule : sc_core::sc_module {
    uint64_t seed;
    bool deterministic;

    explicit TrngModule(sc_core::sc_module_name nm,
                        uint64_t seed_val = 0x9e3779b97f4a7c15ULL)
        : sc_core::sc_module(nm), seed(seed_val), deterministic(true) {}

    void reset()
    {
        state_ = seed;
        ctrl_ = 0;
    }

    uint32_t read_reg(uint32_t off)
    {
        switch (off) {
        case 0x00:
            return (ctrl_ & 1u) ? next_word() : 0;
        case 0x04:
            return ((ctrl_ & 1u) ? 1u : 0u) | (deterministic ? 2u : 0u);
        case 0x08:
            return ctrl_;
        default:
            return 0;
        }
    }

    void write_reg(uint32_t off, uint32_t val)
    {
        if (off == 0x08) {
            ctrl_ = val & 1u;
        }
    }

private:
    uint32_t next_word()
    {
        if (deterministic) {
            uint64_t x = state_;
            x ^= x >> 12;
            x ^= x << 25;
            x ^= x >> 27;
            state_ = x;
            return (uint32_t)((x * 0x2545F4914F6CDD1DULL) >> 32);
        }
        uint32_t v = 0;
        CryptoEngine::random_bytes(reinterpret_cast<uint8_t *>(&v), sizeof(v));
        return v;
    }

    uint64_t state_ = 0;
    uint32_t ctrl_ = 0;
};

} // namespace autovsoc
