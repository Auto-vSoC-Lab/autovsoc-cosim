#pragma once

#include <cstdint>
#include <string>

#include "infrastructure/reset_domain.h"

namespace autovsoc {

// Reduced watchdog with timeout/window model (Phase 10): asks the Phase 7
// ResetDomainController for reset of only its configured domain.
class Watchdog {
public:
    explicit Watchdog(ResetDomainController *reset = nullptr,
                      ResetDomain domain = ResetDomain::App);

    bool configure(uint64_t timeout_ns, uint64_t window_ns = 0,
                   std::string *err = nullptr);
    bool enable(bool on, std::string *err = nullptr);
    bool enabled() const { return enabled_; }
    bool kick(std::string *err = nullptr);
    void advance_ns(uint64_t dt);
    bool timed_out() const { return timed_out_; }
    uint32_t timeout_count() const { return timeout_count_; }
    uint32_t window_violations() const { return window_violations_; }
    void reset();

private:
    void trigger_reset();

    ResetDomainController *reset_;
    ResetDomain domain_;
    uint64_t timeout_ns_ = 0;
    uint64_t window_ns_ = 0;
    uint64_t elapsed_ns_ = 0;
    bool enabled_ = false;
    bool timed_out_ = false;
    uint32_t timeout_count_ = 0;
    uint32_t window_violations_ = 0;
};

} // namespace autovsoc
