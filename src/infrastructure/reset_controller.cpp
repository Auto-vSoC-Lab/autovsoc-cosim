#include "infrastructure/reset_controller.h"

namespace autovsoc {

void ResetController::register_device(uint32_t id, ResetFn fn)
{
    if (fn) {
        devices_[id] = std::move(fn);
    }
}

bool ResetController::reset_module(uint32_t id)
{
    auto it = devices_.find(id);
    if (it == devices_.end()) {
        return false;
    }
    it->second();
    if (on_reset_) {
        on_reset_(id);
    }
    return true;
}

void ResetController::register_domain(ResetDomain domain, ResetFn fn)
{
    if (fn) {
        domains_[domain] = std::move(fn);
    }
}

bool ResetController::reset_domain(ResetDomain domain)
{
    auto it = domains_.find(domain);
    if (it == domains_.end()) {
        return false;
    }
    it->second();
    return true;
}

void ResetController::set_on_reset(std::function<void(uint32_t)> cb)
{
    on_reset_ = std::move(cb);
}

} // namespace autovsoc
