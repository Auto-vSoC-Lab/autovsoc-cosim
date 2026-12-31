#pragma once

#include <cstdint>

#include "interconnect/dma_attributes.h"
#include "smmu/descriptor.h"
#include "smmu/translation_context.h"

namespace autovsoc {

// Dedicated direct read-only memory path for the page-table walker; it must
// bypass firewall/SMMU recursion (caller supplies QemuRamBackend/other target).
class WalkerMemory {
public:
    virtual ~WalkerMemory() = default;
    virtual bool read(uint64_t address, uint8_t *buf, size_t length) = 0;
};

class PageTableWalker {
public:
    explicit PageTableWalker(WalkerMemory *memory = nullptr) : memory_(memory) {}

    void set_memory(WalkerMemory *memory) { memory_ = memory; }
    bool walk(const SmmuContext &ctx, uint16_t stream_id, uint64_t iova,
              const DmaAttributes &attrs, uint64_t &pa, FaultReason &reason,
              SmmuLeaf *leaf_out = nullptr);

private:
    bool read_descriptor(uint64_t addr, uint64_t &raw, FaultReason &reason);

    WalkerMemory *memory_;
};

} // namespace autovsoc
