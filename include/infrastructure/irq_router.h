#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace autovsoc {

struct IrqSource {
    uint32_t source_id = 0;
    std::string name;
    std::string target_domain;
    uint32_t vector = 0;
    bool level = true;
    bool latch = true;
    bool w1c = true;
    bool secure_routed = false;
};

struct IrqSourceState {
    bool input = false;
    bool prev_input = false;
    bool status = false;
    bool line = false;
};

class IrqRouter {
public:
    IrqRouter();
    bool add_source(const IrqSource &source, std::string *err = nullptr);
    const IrqSource *find(uint32_t source_id) const;
    const std::vector<IrqSource> &sources() const
    {
        return sources_;
    }

    // Runtime level/edge latching and W1C state (legacy 8 sources preserved).
    bool set_input(uint32_t source_id, bool high);
    bool irq_line(uint32_t source_id) const;
    bool status(uint32_t source_id) const;
    bool clear_w1c(uint32_t source_id);
    const IrqSourceState *state(uint32_t source_id) const;

private:
    std::vector<IrqSource> sources_;
    std::map<uint32_t, IrqSourceState> states_;
};

} // namespace autovsoc
