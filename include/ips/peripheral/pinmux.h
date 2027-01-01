#pragma once

#include <cstdint>
#include <map>
#include <string>

namespace autovsoc {

// Reduced 32-pin pinmux: function selection and conflict detection (one
// function per pin, one pin per function). No analog/drive strength model.
class PinMux {
public:
    PinMux();

    bool set_function(uint32_t pin, const std::string &function,
                      std::string *err = nullptr);
    bool release(uint32_t pin);
    const std::string &function(uint32_t pin) const;
    bool is_assigned(uint32_t pin) const;
    uint32_t conflicts() const { return conflicts_; }
    void reset();

private:
    std::map<uint32_t, std::string> pins_;
    uint32_t conflicts_ = 0;
};

} // namespace autovsoc
