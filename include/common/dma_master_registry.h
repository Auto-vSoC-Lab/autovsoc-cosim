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
    uint16_t logical_master_id = 0;
    uint16_t stream_id = 0;
};

inline const DmaMasterConfig *dma_master_table()
{
    static const DmaMasterConfig table[] = {
        {"system", 0, "generic QEMU memory path", 0, 0x001},
        {"isp", 2, "QEMU DMA-fabric ISP master", 2, 0x010},
        {"ldc", 3, "QEMU DMA-fabric LDC master", 3, 0x011},
        {"npu_dma", 0, "SystemC direct NPU master", 4, 0x020},
        {"gpu_dma", 0, "SystemC direct GPU master", 5, 0x030},
        {"display_dma", 0, "SystemC direct display master", 6, 0x040},
        {"codec_dma", 0, "SystemC direct codec master", 7, 0x050},
        {"system_dmac", 0, "Phase 7 System DMAC master", 8, 0x002},
        {"pcie_dma", 0, "PCIe endpoint master", 9, 0x080},
        {"ethernet_dma", 0, "Ethernet descriptor master", 10, 0x090},
        {"ufs_dma", 0, "UFS host master", 11, 0x0a0},
        {"sail_dmac", 0, "SAIL fabric master", 12, 0x060},
        {"scp_dma", 0, "SCP fabric master", 13, 0x070},
    };
    return table;
}

inline size_t dma_master_count()
{
    return 13;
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
