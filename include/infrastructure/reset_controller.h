#pragma once

#include <cstdint>
#include <functional>
#include <map>

namespace autovsoc {

// Maps QEMU module device ids 1..6 to registered reset callbacks. Active-high
// reset method matches the QEMU RP_DEV_CTRL write notification path.
class ResetController {
public:
    using ResetFn = std::function<void()>;

    void register_device(uint32_t id, ResetFn fn);
    bool reset_module(uint32_t id);

    void set_on_reset(std::function<void(uint32_t)> cb);

private:
    std::map<uint32_t, ResetFn> devices_;
    std::function<void(uint32_t)> on_reset_;
};

} // namespace autovsoc
