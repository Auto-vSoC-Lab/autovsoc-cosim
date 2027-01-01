#pragma once

#include <cstdint>

namespace autovsoc {

// Reduced 32-pin GPIO block (Phase 10, hardware-local/test-only): direction,
// output/input levels, pinmux ownership, IRQ status/W1C.
class GpioController {
public:
    enum class Trigger : uint32_t { High = 0, Low = 1, Rising = 2, Falling = 3, Both = 4 };

    GpioController();

    bool configure_pin(uint32_t pin, bool output, Trigger trigger = Trigger::Rising,
                       bool irq_enable = false);
    void write_pins(uint32_t value, uint32_t mask = 0xffffffffu);
    void set_input(uint32_t levels);
    uint32_t read_pins() const;
    uint32_t irq_status() const { return irq_status_; }
    void clear_irq(uint32_t bits) { irq_status_ &= ~bits; }
    bool irq() const { return (irq_status_ & irq_enable_) != 0; }
    void set_pin_function(uint32_t pin, const char *function);
    const char *pin_function(uint32_t pin) const;
    void reset();

private:
    void update_irq(uint32_t old_inputs, uint32_t new_inputs);
    uint32_t directions_ = 0; // 1=output
    uint32_t outputs_ = 0;
    uint32_t inputs_ = 0;
    uint32_t irq_enable_ = 0;
    uint32_t irq_status_ = 0;
    Trigger trigger_[32] = {};
    const char *function_[32] = {};
};

} // namespace autovsoc
