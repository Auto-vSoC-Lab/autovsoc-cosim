#pragma once

#include <cstdint>

namespace autovsoc {

// Level semantics: irq = (status & enable) != 0. Status latches until W1C
// clear; enable masks delivery only.
class IrqController {
public:
    void latch(uint32_t bits)
    {
        status_ |= bits;
    }

    void clear_w1c(uint32_t bits)
    {
        status_ &= ~bits;
    }

    void set_enable(uint32_t mask)
    {
        enable_ = mask;
    }

    uint32_t status() const
    {
        return status_;
    }

    uint32_t enable() const
    {
        return enable_;
    }

    bool irq() const
    {
        return (status_ & enable_) != 0;
    }

    void reset()
    {
        status_ = 0;
        enable_ = 0;
    }

private:
    uint32_t status_ = 0;
    uint32_t enable_ = 0;
};

} // namespace autovsoc
