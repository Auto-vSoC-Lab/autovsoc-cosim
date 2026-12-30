#pragma once
#include <systemc>
#include <cstdint>

namespace autovsoc {

enum LifecycleState : uint32_t {
    LIFECYCLE_OPEN = 0,
    LIFECYCLE_PROVISIONED = 1,
    LIFECYCLE_LOCKED = 2,
    LIFECYCLE_RMA = 3,
};

// Secure debug / lifecycle controller. State persists across non-system reset.
struct SecdebugModule : sc_core::sc_module {
    explicit SecdebugModule(sc_core::sc_module_name nm)
        : sc_core::sc_module(nm) {}

    // Lifecycle state persists across non-system reset.
    void reset() {}

    uint32_t state() const { return state_; }
    bool debug_enabled() const { return debug_enable_ != 0; }

    uint32_t read_reg(uint32_t off)
    {
        switch (off) {
        case 0x00:
            return state_;
        case 0x08:
            return debug_enable_;
        case 0x0c:
            return (debug_enable_ ? 1u : 0u) |
                   (state_ >= LIFECYCLE_LOCKED ? 2u : 0u) |
                   (state_ == LIFECYCLE_RMA ? 4u : 0u);
        default:
            return 0;
        }
    }

    void write_reg(uint32_t off, uint32_t val)
    {
        switch (off) {
        case 0x04:
            if (val == state_ + 1 && state_ < LIFECYCLE_RMA) {
                state_ = val;
                if (state_ >= LIFECYCLE_LOCKED) {
                    debug_enable_ = 0;
                }
            }
            break;
        case 0x08:
            if (state_ < LIFECYCLE_LOCKED) {
                debug_enable_ = val & 1u;
            }
            break;
        default:
            break;
        }
    }

private:
    uint32_t state_ = LIFECYCLE_OPEN;
    uint32_t debug_enable_ = 0;
};

} // namespace autovsoc
