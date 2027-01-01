#pragma once

#include <cstdint>

namespace autovsoc {

enum class PllState { Off, Locking, Locked, Fault };

inline const char *to_string(PllState s)
{
    switch (s) {
    case PllState::Off: return "off";
    case PllState::Locking: return "locking";
    case PllState::Locked: return "locked";
    case PllState::Fault: return "fault";
    }
    return "unknown";
}

// Reduced PLL behavioral model (Phase 7): OFF/LOCKING/LOCKED/FAULT with
// configurable lock delay. No analog/jitter model.
class PllModel {
public:
    explicit PllModel(double lock_delay_ns = 1000.0,
                      double target_freq_mhz = 1000.0);

    void set_lock_delay_ns(double ns);
    double lock_delay_ns() const { return lock_delay_ns_; }
    void set_target_freq_mhz(double mhz);
    double target_freq_mhz() const { return target_freq_mhz_; }

    bool start();
    void power_off();
    void advance_ns(double dt);
    void force_fault();
    void clear_fault();
    void reset();

    PllState state() const { return state_; }
    double current_freq_mhz() const;
    double locked_elapsed_ns() const { return elapsed_ns_; }

private:
    double lock_delay_ns_;
    double target_freq_mhz_;
    double elapsed_ns_ = 0.0;
    PllState state_ = PllState::Off;
};

} // namespace autovsoc
