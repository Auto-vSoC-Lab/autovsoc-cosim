#pragma once

#include <cstdint>
#include <map>

#include "memory/dram_timing.h"
#include "memory/memory_target.h"

namespace autovsoc {

struct DramStats {
    uint64_t requests = 0;
    uint64_t row_hits = 0;
    uint64_t row_conflicts = 0;
    uint64_t row_misses = 0;
    uint64_t read_bytes = 0;
    uint64_t write_bytes = 0;
    uint64_t service_time_ns_total = 0;
};

// Behavioral DRAM timing front-end over a MemoryTarget backend (e.g.
// QemuRamBackend or a SystemC SparseMemory in tests). It never owns a second
// copy of DRAM bytes; it adds DRAM ACT/PRE/row/burst service time once inside
// T_target_service_ns and owns no fabric link timing.
class DramController : public MemoryTarget {
public:
    DramController(MemoryTarget *backend, uint64_t base, uint64_t size,
                   const DramTimingConfig &timing = {});

    const char *name() const override { return "dram_controller"; }
    MemoryResult read(const MemoryRequest &request) override;
    MemoryResult write(const MemoryRequest &request) override;

    void reset();
    const DramStats &stats() const { return stats_; }
    const DramTimingConfig &timing() const { return timing_; }

private:
    enum class LastOp { None, Read, Write };
    struct BankState {
        uint64_t open_row = 0;
        bool row_open = false;
        LastOp last_op = LastOp::None;
    };

    MemoryResult transfer(const MemoryRequest &request, bool is_write);
    uint32_t bank_index(uint64_t address) const;
    uint64_t row_index(uint64_t address) const;

    MemoryTarget *backend_;
    uint64_t base_;
    uint64_t size_;
    DramTimingConfig timing_;
    bool valid_ = true;
    std::map<uint32_t, BankState> banks_;
    DramStats stats_;
};

} // namespace autovsoc
