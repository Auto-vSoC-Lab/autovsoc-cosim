#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace autovsoc {

struct DeviceEntry {
    uint32_t device_id = 0;
    std::string name;
    std::string region_id;
    std::string owner;
    bool legacy = false;
};

class DeviceRegistry {
public:
    static constexpr uint32_t kMinProxyGroupId = 100;
    static constexpr uint32_t kMaxProxyGroupId = 199;
    static constexpr uint32_t kMinControlId = 200;
    static constexpr uint32_t kMaxControlId = 299;
    static constexpr uint32_t kMinIrqWireId = 300;
    static constexpr uint32_t kMaxIrqWireId = 399;

    bool add_device(const DeviceEntry &entry, std::string *err = nullptr);
    bool add_legacy_devices(std::string *err = nullptr);
    const DeviceEntry *find(uint32_t device_id) const;
    const DeviceEntry *find_by_name(const std::string &name) const;
    const std::vector<DeviceEntry> &entries() const
    {
        return entries_;
    }
    static bool is_reserved_legacy_id(uint32_t id);

private:
    std::vector<DeviceEntry> entries_;
};

} // namespace autovsoc
