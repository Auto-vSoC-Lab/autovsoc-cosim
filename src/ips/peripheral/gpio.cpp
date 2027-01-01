#include "ips/peripheral/gpio.h"

#include <cstring>

namespace autovsoc {

GpioController::GpioController()
{
    reset();
}

void GpioController::reset()
{
    directions_ = 0;
    outputs_ = 0;
    inputs_ = 0;
    irq_enable_ = 0;
    irq_status_ = 0;
    for (uint32_t i = 0; i < 32; ++i) {
        trigger_[i] = Trigger::Rising;
        function_[i] = nullptr;
    }
}

bool GpioController::configure_pin(uint32_t pin, bool output, Trigger trigger,
                                   bool irq_enable)
{
    if (pin >= 32 || static_cast<uint32_t>(trigger) > 4) {
        return false;
    }
    if (output) {
        directions_ |= (1u << pin);
    } else {
        directions_ &= ~(1u << pin);
    }
    trigger_[pin] = trigger;
    if (irq_enable) {
        irq_enable_ |= (1u << pin);
    } else {
        irq_enable_ &= ~(1u << pin);
    }
    return true;
}

void GpioController::write_pins(uint32_t value, uint32_t mask)
{
    outputs_ = (outputs_ & ~mask) | (value & mask);
}

uint32_t GpioController::read_pins() const
{
    return (outputs_ & directions_) | (inputs_ & ~directions_);
}

void GpioController::set_pin_function(uint32_t pin, const char *function)
{
    if (pin < 32) {
        function_[pin] = function;
    }
}

const char *GpioController::pin_function(uint32_t pin) const
{
    return pin < 32 ? function_[pin] : nullptr;
}

void GpioController::update_irq(uint32_t old_inputs, uint32_t new_inputs)
{
    for (uint32_t pin = 0; pin < 32; ++pin) {
        if (!(irq_enable_ & (1u << pin)) || (directions_ & (1u << pin))) {
            continue;
        }
        const bool old_h = (old_inputs & (1u << pin)) != 0;
        const bool new_h = (new_inputs & (1u << pin)) != 0;
        bool fire = false;
        switch (trigger_[pin]) {
        case Trigger::High: fire = new_h; break;
        case Trigger::Low: fire = !new_h; break;
        case Trigger::Rising: fire = !old_h && new_h; break;
        case Trigger::Falling: fire = old_h && !new_h; break;
        case Trigger::Both: fire = old_h != new_h; break;
        }
        if (fire) {
            irq_status_ |= (1u << pin);
        }
    }
}

void GpioController::set_input(uint32_t levels)
{
    const uint32_t old = inputs_;
    inputs_ = levels & 0xffffffffu;
    update_irq(old, inputs_);
}

} // namespace autovsoc
