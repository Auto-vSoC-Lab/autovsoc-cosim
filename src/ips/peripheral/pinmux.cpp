#include "ips/peripheral/pinmux.h"

namespace autovsoc {

PinMux::PinMux() = default;

bool PinMux::set_function(uint32_t pin, const std::string &function,
                          std::string *err)
{
    if (pin >= 32 || function.empty()) {
        conflicts_++;
        if (err) *err = "BAD_CONFIG";
        return false;
    }
    auto pit = pins_.find(pin);
    if (pit != pins_.end() && pit->second != function) {
        conflicts_++;
        if (err) *err = "PIN_CONFLICT";
        return false;
    }
    for (const auto &kv : pins_) {
        if (kv.first != pin && kv.second == function) {
            conflicts_++;
            if (err) *err = "FUNCTION_CONFLICT";
            return false;
        }
    }
    pins_[pin] = function;
    return true;
}

bool PinMux::release(uint32_t pin)
{
    return pins_.erase(pin) != 0;
}

const std::string &PinMux::function(uint32_t pin) const
{
    static const std::string empty;
    auto it = pins_.find(pin);
    return it == pins_.end() ? empty : it->second;
}

bool PinMux::is_assigned(uint32_t pin) const
{
    return pins_.count(pin) != 0;
}

void PinMux::reset()
{
    pins_.clear();
    conflicts_ = 0;
}

} // namespace autovsoc
