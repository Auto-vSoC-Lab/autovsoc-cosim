#include "infrastructure/reset_domain.h"

namespace autovsoc {

ResetDomainController::ResetDomainController()
{
    static const ResetDomain all[] = {
        ResetDomain::Por, ResetDomain::App, ResetDomain::Video,
        ResetDomain::Npu, ResetDomain::Security, ResetDomain::Sail,
        ResetDomain::Scp, ResetDomain::Hsio, ResetDomain::Ddr,
    };
    for (ResetDomain d : all) {
        in_reset_[d] = false;
        generations_[d] = 0;
    }
}

bool ResetDomainController::is_known(ResetDomain domain) const
{
    return in_reset_.count(domain) != 0;
}

bool ResetDomainController::register_handler(ResetDomain domain, PhaseFn fn,
                                             std::string *err)
{
    if (!is_known(domain) || !fn) {
        if (err) {
            *err = "invalid reset domain handler";
        }
        return false;
    }
    handlers_[domain] = std::move(fn);
    return true;
}

bool ResetDomainController::set_dependencies(
    ResetDomain domain, const std::vector<ResetDomain> &deps, std::string *err)
{
    if (!is_known(domain)) {
        if (err) {
            *err = "unknown reset domain";
        }
        return false;
    }
    for (ResetDomain d : deps) {
        if (!is_known(d) || d == domain) {
            if (err) {
                *err = "invalid reset dependency";
            }
            return false;
        }
    }
    deps_[domain] = deps;
    return true;
}

void ResetDomainController::emit(ResetDomain domain, ResetPhase phase)
{
    auto it = handlers_.find(domain);
    if (it != handlers_.end()) {
        it->second(domain, phase);
    }
    if (trace_ && trace_->enabled() &&
        (phase == ResetPhase::Assert || phase == ResetPhase::Release)) {
        TraceRecord rec;
        rec.event = phase == ResetPhase::Assert ? TraceEvent::ResetAssert
                                                : TraceEvent::ResetComplete;
        rec.ip = reset_domain_name(domain);
        rec.generation = generations_[domain];
        rec.op = static_cast<uint32_t>(phase);
        rec.addr = 0;
        rec.bytes = 0;
        rec.result = static_cast<uint32_t>(phase);
        trace_->emit(rec);
    }
}

bool ResetDomainController::assert_reset(ResetDomain domain, std::string *err)
{
    if (!is_known(domain)) {
        if (err) {
            *err = "unknown reset domain";
        }
        return false;
    }
    if (in_reset_[domain]) {
        return true; // idempotent while asserted
    }
    in_reset_[domain] = true;
    emit(domain, ResetPhase::Assert);
    generations_[domain]++;
    emit(domain, ResetPhase::GenerationBump);
    emit(domain, ResetPhase::BlockNew);
    emit(domain, ResetPhase::CancelUncommitted);
    emit(domain, ResetPhase::PreserveCommitted);
    emit(domain, ResetPhase::ClearVolatileIrq);
    emit(domain, ResetPhase::ZeroizeKeys);
    return true;
}

bool ResetDomainController::release_reset(ResetDomain domain, std::string *err)
{
    if (!is_known(domain)) {
        if (err) {
            *err = "unknown reset domain";
        }
        return false;
    }
    if (!in_reset_[domain]) {
        return true;
    }
    auto dit = deps_.find(domain);
    if (dit != deps_.end()) {
        for (ResetDomain dep : dit->second) {
            if (in_reset_[dep]) {
                if (err) {
                    *err = "reset dependency still asserted";
                }
                return false;
            }
        }
    }
    emit(domain, ResetPhase::RestoreClockPower);
    in_reset_[domain] = false;
    emit(domain, ResetPhase::Release);
    return true;
}

bool ResetDomainController::request_reset(ResetDomain domain, std::string *err)
{
    if (!assert_reset(domain, err)) {
        return false;
    }
    return release_reset(domain, err);
}

bool ResetDomainController::in_reset(ResetDomain domain) const
{
    auto it = in_reset_.find(domain);
    return it != in_reset_.end() && it->second;
}

uint32_t ResetDomainController::generation(ResetDomain domain) const
{
    auto it = generations_.find(domain);
    return it == generations_.end() ? 0 : it->second;
}

bool ResetDomainController::admit(ResetDomain domain, std::string *err) const
{
    if (!is_known(domain) || in_reset(domain)) {
        if (err) {
            *err = "RESET_BLOCKED";
        }
        return false;
    }
    return true;
}

void ResetDomainController::reset_all_state()
{
    for (auto &kv : in_reset_) {
        kv.second = false;
    }
    for (auto &kv : generations_) {
        kv.second = 0;
    }
}

} // namespace autovsoc
