#pragma once

#include <cstdint>
#include <string>

#include "interconnect/dma_fabric.h"
#include "smmu/fault_queue.h"
#include "smmu/page_table_walker.h"
#include "smmu/tlb.h"
#include "smmu/translation_context.h"

namespace autovsoc {

// Reduced MMU-L1 SystemMMU (not ARM SMMUv3 compliant). Used as the Phase 4
// stage-3/4 hook; Phase 3 fabric defaults remain BYPASS until this is attached.
class SystemMmu : public DmaSmmuHook {
public:
    void set_enabled(bool enabled) { enabled_ = enabled; }
    bool enabled() const { return enabled_; }
    void set_walker_memory(WalkerMemory *memory)
    {
        walker_mem_ = memory;
        walker_.set_memory(memory);
    }
    void configure_guest_context_table(WalkerMemory *memory, uint64_t base,
                                       uint32_t bytes)
    {
        if (memory) {
            set_walker_memory(memory);
        }
        guest_mode_ = true;
        strtab_base_ = base;
        strtab_bytes_ = bytes;
    }
    void disable_guest_context_table() { guest_mode_ = false; }
    bool guest_context_table_enabled() const { return guest_mode_; }
    bool read_guest_context(uint16_t stream_id, SmmuContext &ctx,
                            FaultReason &reason) const;
    void reset_transient();

    bool configure_stream(uint16_t stream_id, const SmmuContext &ctx,
                          std::string *err = nullptr);
    bool invalidate_all();
    bool invalidate_context(uint16_t stream_id, std::string *err = nullptr);
    bool invalidate_range(uint16_t stream_id, uint64_t iova, uint64_t pages,
                          std::string *err = nullptr);

    DmaError translate(const DmaRequest &request, uint64_t address,
                       size_t length, uint64_t &out_address) override;
    bool translate_addr(uint16_t stream_id, uint64_t iova, size_t length,
                        const DmaAttributes &attrs, uint64_t &pa,
                        FaultReason &reason);
    bool translate_addr_for_requester(uint16_t stream_id, uint64_t iova,
                                      size_t length, const DmaAttributes &attrs,
                                      uint16_t requester_id, uint64_t &pa,
                                      FaultReason &reason);

    FaultQueue &faults() { return faults_; }
    const FaultQueue &faults() const { return faults_; }
    StreamTable &streams() { return streams_; }
    const StreamTable &streams() const { return streams_; }
    Tlb &tlb() { return tlb_; }
    const Tlb &tlb() const { return tlb_; }
    uint64_t page_walks() const { return page_walks_; }

private:
    void record_fault(const SmmuContext *ctx, uint16_t stream_id,
                      uint64_t iova, FaultReason reason,
                      const DmaAttributes &attrs, uint64_t pa, bool has_pa);

    bool enabled_ = true;
    bool guest_mode_ = false;
    uint64_t strtab_base_ = 0;
    uint32_t strtab_bytes_ = 0;
    WalkerMemory *walker_mem_ = nullptr;
    StreamTable streams_;
    Tlb tlb_;
    PageTableWalker walker_;
    FaultQueue faults_;
    uint64_t page_walks_ = 0;
};

} // namespace autovsoc
