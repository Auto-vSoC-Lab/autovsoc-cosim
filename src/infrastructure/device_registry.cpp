#include "infrastructure/device_registry.h"

#include "infrastructure/device_map.h"

namespace autovsoc {

bool DeviceRegistry::is_reserved_legacy_id(uint32_t id)
{
    return (id >= 1 && id <= 6) || id == 20 || id == 90 || id == 500;
}

bool DeviceRegistry::add_device(const DeviceEntry &entry, std::string *err)
{
    auto fail = [&](const std::string &msg) {
        if (err) {
            *err = msg;
        }
        return false;
    };
    if (entry.device_id == 0 || entry.name.empty()) {
        return fail("device id must be non-zero and name non-empty");
    }
    if (is_reserved_legacy_id(entry.device_id) && !entry.legacy) {
        return fail("reserved legacy device id " +
                    std::to_string(entry.device_id) +
                    " cannot be reallocated");
    }
    if (!entry.legacy) {
        bool in_range =
            (entry.device_id >= kMinProxyGroupId &&
             entry.device_id <= kMaxProxyGroupId) ||
            (entry.device_id >= kMinControlId &&
             entry.device_id <= kMaxControlId) ||
            (entry.device_id >= kMinIrqWireId &&
             entry.device_id <= kMaxIrqWireId);
        if (!in_range) {
            return fail("new device id " + std::to_string(entry.device_id) +
                        " outside manifest allocation ranges");
        }
    }
    for (const DeviceEntry &e : entries_) {
        if (e.device_id == entry.device_id) {
            return fail("duplicate device id " + std::to_string(entry.device_id));
        }
        if (e.name == entry.name) {
            return fail("duplicate device name " + entry.name);
        }
        if (!entry.region_id.empty() && e.region_id == entry.region_id) {
            return fail("duplicate device region " + entry.region_id);
        }
    }
    entries_.push_back(entry);
    return true;
}

bool DeviceRegistry::add_legacy_devices(std::string *err)
{
    const DeviceMapEntry *table = device_map();
    for (size_t i = 0; i < device_map_count(); i++) {
        DeviceEntry e;
        e.device_id = table[i].device_id;
        e.name = table[i].name;
        e.region_id = "legacy_dev_" + std::to_string(table[i].device_id);
        e.owner = "systemc";
        e.legacy = true;
        if (!add_device(e, err)) {
            return false;
        }
    }
    return true;
}

const DeviceEntry *DeviceRegistry::find(uint32_t device_id) const
{
    for (const DeviceEntry &e : entries_) {
        if (e.device_id == device_id) {
            return &e;
        }
    }
    return nullptr;
}

const DeviceEntry *DeviceRegistry::find_by_name(const std::string &name) const
{
    for (const DeviceEntry &e : entries_) {
        if (e.name == name) {
            return &e;
        }
    }
    return nullptr;
}

} // namespace autovsoc
