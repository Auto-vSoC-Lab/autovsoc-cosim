#pragma once

#include <cstdint>
#include <map>
#include <string>

namespace autovsoc {

class IrqAggregator {
public:
    static constexpr uint32_t kLegacyWireCount = 8;

    void set_qwp2_passed(bool passed)
    {
        qwp2_passed_ = passed;
    }
    bool qwp2_passed() const
    {
        return qwp2_passed_;
    }
    bool map_legacy(uint32_t source_id, uint32_t wire,
                    std::string *err = nullptr);
    bool map_new_wire(uint32_t source_id, uint32_t wire,
                      std::string *err = nullptr);
    bool wire_for(uint32_t source_id, uint32_t &wire) const;
    bool is_unavailable(uint32_t source_id) const
    {
        return unavailable_.count(source_id) != 0;
    }

private:
    bool qwp2_passed_ = false;
    std::map<uint32_t, uint32_t> mapping_;
    std::map<uint32_t, uint32_t> unavailable_;
};

} // namespace autovsoc
