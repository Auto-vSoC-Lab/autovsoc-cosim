#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "common/trace.h"
#include "infrastructure/reset_controller.h"

namespace autovsoc {

enum class ResetPhase {
    Assert,
    GenerationBump,
    BlockNew,
    CancelUncommitted,
    PreserveCommitted,
    ClearVolatileIrq,
    ZeroizeKeys,
    RestoreClockPower,
    Release,
};

inline const char *reset_phase_name(ResetPhase p)
{
    switch (p) {
    case ResetPhase::Assert: return "ASSERT";
    case ResetPhase::GenerationBump: return "GENERATION_BUMP";
    case ResetPhase::BlockNew: return "BLOCK_NEW";
    case ResetPhase::CancelUncommitted: return "CANCEL_UNCOMMITTED";
    case ResetPhase::PreserveCommitted: return "PRESERVE_COMMITTED";
    case ResetPhase::ClearVolatileIrq: return "CLEAR_VOLATILE_IRQ";
    case ResetPhase::ZeroizeKeys: return "ZEROIZE_KEYS";
    case ResetPhase::RestoreClockPower: return "RESTORE_CLOCK_POWER";
    case ResetPhase::Release: return "RELEASE";
    }
    return "UNKNOWN";
}

// Ordered reset-domain controller (Phase 7 single owner). Handles 9 domains
// with independent pulse/reset isolation, generations, dependency-gated release,
// admission blocking and reset trace.
class ResetDomainController {
public:
    using PhaseFn = std::function<void(ResetDomain, ResetPhase)>;

    ResetDomainController();

    bool register_handler(ResetDomain domain, PhaseFn fn,
                          std::string *err = nullptr);
    bool set_dependencies(ResetDomain domain,
                          const std::vector<ResetDomain> &deps,
                          std::string *err = nullptr);
    bool assert_reset(ResetDomain domain, std::string *err = nullptr);
    bool release_reset(ResetDomain domain, std::string *err = nullptr);
    bool request_reset(ResetDomain domain, std::string *err = nullptr);

    bool in_reset(ResetDomain domain) const;
    uint32_t generation(ResetDomain domain) const;
    bool admit(ResetDomain domain, std::string *err = nullptr) const;
    void set_trace(TraceSink *trace) { trace_ = trace; }
    void reset_all_state();

private:
    void emit(ResetDomain domain, ResetPhase phase);
    bool is_known(ResetDomain domain) const;

    std::map<ResetDomain, PhaseFn> handlers_;
    std::map<ResetDomain, std::vector<ResetDomain>> deps_;
    std::map<ResetDomain, bool> in_reset_;
    std::map<ResetDomain, uint32_t> generations_;
    TraceSink *trace_ = nullptr;
};

} // namespace autovsoc
