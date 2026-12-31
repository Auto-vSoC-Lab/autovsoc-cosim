#pragma once

#include <cstdint>
#include <cstddef>

namespace autovsoc {

struct DeviceMapEntry {
    uint32_t device_id;
    const char *name;
    uint32_t rp_dev;
    uint64_t mmio_base;
    uint64_t mmio_size;
};

inline const DeviceMapEntry *device_map()
{
    static const DeviceMapEntry table[] = {
        {1, "HSM/SIP", 1, 0x24000000ULL, 0x1000},
        {2, "TRNG", 2, 0x24200000ULL, 0x1000},
        {3, "SecDebug", 3, 0x24300000ULL, 0x1000},
        {4, "BootCtrl", 4, 0x10008000ULL, 0x1000},
        {5, "ISP", 5, 0x22100000ULL, 0x1000},
        {6, "LDC", 6, 0x22200000ULL, 0x1000},
    };
    return table;
}

inline size_t device_map_count()
{
    return 6;
}

inline const DeviceMapEntry *find_device(uint32_t device_id)
{
    const DeviceMapEntry *table = device_map();
    for (size_t i = 0; i < device_map_count(); i++) {
        if (table[i].device_id == device_id) {
            return &table[i];
        }
    }
    return nullptr;
}

inline const DeviceMapEntry *find_device_by_name(const char *name)
{
    if (!name) {
        return nullptr;
    }
    const DeviceMapEntry *table = device_map();
    for (size_t i = 0; i < device_map_count(); i++) {
        const char *a = table[i].name;
        const char *b = name;
        while (*a && *b && *a == *b) {
            ++a;
            ++b;
        }
        if (*a == '\0' && *b == '\0') {
            return &table[i];
        }
    }
    return nullptr;
}

inline uint64_t device_mmio_base(uint32_t device_id)
{
    const DeviceMapEntry *d = find_device(device_id);
    return d ? d->mmio_base : 0;
}

inline uint64_t device_mmio_size(uint32_t device_id)
{
    const DeviceMapEntry *d = find_device(device_id);
    return d ? d->mmio_size : 0;
}

} // namespace autovsoc
