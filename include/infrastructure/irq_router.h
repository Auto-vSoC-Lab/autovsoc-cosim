#pragma once

#include <cstdint>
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

private:
    std::vector<IrqSource> sources_;
};

} // namespace autovsoc
