#include "infrastructure/irq_aggregator.h"

namespace autovsoc {

bool IrqAggregator::map_legacy(uint32_t source_id, uint32_t wire,
                               std::string *err)
{
    if (wire >= kLegacyWireCount) {
        if (err) {
            *err = "legacy IRQ wire out of range";
        }
        return false;
    }
    if (mapping_.count(source_id) || unavailable_.count(source_id)) {
        if (err) {
            *err = "IRQ source already mapped";
        }
        return false;
    }
    mapping_[source_id] = wire;
    return true;
}

bool IrqAggregator::map_new_wire(uint32_t source_id, uint32_t wire,
                                 std::string *err)
{
    if (!qwp2_passed_) {
        if (err) {
            *err = "new IRQ wire requires QWP-2 pass";
        }
        return false;
    }
    if (wire < kLegacyWireCount) {
        if (err) {
            *err = "new IRQ wire must be outside legacy 0..7 range";
        }
        return false;
    }
    if (mapping_.count(source_id) || unavailable_.count(source_id)) {
        if (err) {
            *err = "IRQ source already mapped";
        }
        return false;
    }
    mapping_[source_id] = wire;
    return true;
}

bool IrqAggregator::wire_for(uint32_t source_id, uint32_t &wire) const
{
    auto it = mapping_.find(source_id);
    if (it == mapping_.end()) {
        return false;
    }
    wire = it->second;
    return true;
}

} // namespace autovsoc
