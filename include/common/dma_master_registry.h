#pragma once

#include <cstdint>
#include <cstring>

namespace autovsoc {

// qemu_master_id is a QEMU routing key consumed by the Remote-Port
// busaccess master_id field. It is NOT a generic Arm SMMU StreamID.
struct DmaMasterConfig {
    const char *name;
    uint16_t qemu_master_id;
    const char *role;
};

inline const DmaMasterConfig *dma_master_table()
{
    static const DmaMasterConfig table[] = {
        {"system", 0, "generic QEMU memory path"},
        {"isp", 2, "QEMU DMA-fabric ISP master"},
        {"ldc", 3, "QEMU DMA-fabric LDC master"},
    };
    return table;
}

inline size_t dma_master_count()
{
    return 3;
}

inline const DmaMasterConfig *find_dma_master(const char *name)
{
    if (!name) {
        return nullptr;
    }
    const DmaMasterConfig *table = dma_master_table();
    for (size_t i = 0; i < dma_master_count(); i++) {
        if (std::strcmp(table[i].name, name) == 0) {
            return &table[i];
        }
    }
    return nullptr;
}

} // namespace autovsoc
