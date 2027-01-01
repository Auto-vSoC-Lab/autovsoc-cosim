#pragma once

#include <cstdint>
#include <functional>
#include <string>

#include "interconnect/dma_fabric.h"
#include "ips/npu/npu_engine.h"
#include "ips/npu/npu_scheduler.h"
#include "ips/npu/npu_sram.h"

namespace autovsoc {

// Reduced NPU IP (Phase 8, hardware-local/test-only): one scheduler/queue,
// four abstract lanes, bounded 1 MiB local SRAM, INT8/INT16 ops, DMA via the
// shared 9-stage DmaFabric, status/IRQ/counters and reset cancellation.
class NpuIp {
public:
    static constexpr uint32_t kVersion = 0x00010000;
    static constexpr uint64_t kMaxTensorBytes = 8ull << 20;
    static constexpr uint32_t kLanes = 4;

    enum class ErrorCode : uint32_t {
        None = 0,
        BadOpcode = 1,
        BadDtype = 2,
        BadShape = 3,
        BadBuffer = 4,
        SramOverflow = 5,
        DmaError = 6,
        QueueFull = 7,
        Disabled = 8,
        Unsupported = 9,
        ResetCancelled = 10,
    };

    NpuIp(DmaFabric *fabric = nullptr,
          uint32_t local_sram_bytes = 1u << 20,
          uint32_t queue_depth = 4);

    void set_fabric(DmaFabric *fabric) { fabric_ = fabric; }
    void set_enabled(bool enabled) { enabled_ = enabled; }
    bool enabled() const { return enabled_; }
    void reset();

    bool submit(const NpuCommand &cmd, std::string *err = nullptr);
    bool step(std::string *err = nullptr);
    bool run_all(std::string *err = nullptr);

    uint32_t read_reg(uint32_t offset) const;
    void write_reg(uint32_t offset, uint32_t value);

    bool irq() const { return (irq_status_ & irq_enable_) != 0; }
    uint32_t irq_status() const { return irq_status_; }
    uint32_t irq_enable() const { return irq_enable_; }
    bool busy() const { return busy_; }
    bool done() const { return done_; }
    ErrorCode error_code() const { return error_; }
    uint32_t queue_pending() const { return scheduler_.pending(); }
    uint64_t bytes_read() const { return bytes_read_; }
    uint64_t bytes_written() const { return bytes_written_; }
    uint64_t ops_count() const { return ops_count_; }
    uint64_t commands_done() const { return commands_done_; }
    NpuSram &sram() { return sram_; }
    std::function<void()> on_irq_change;

private:
    bool fail(ErrorCode code);
    bool dma_read(uint64_t addr, uint32_t len, const DmaAttributes &attrs,
                  std::vector<uint8_t> &out);
    bool dma_write(uint64_t addr, const std::vector<uint8_t> &in,
                   const DmaAttributes &attrs);
    void update_irq();

    DmaFabric *fabric_;
    NpuSram sram_;
    NpuScheduler scheduler_;
    bool enabled_ = true;
    bool busy_ = false;
    bool done_ = false;
    ErrorCode error_ = ErrorCode::None;
    uint32_t irq_enable_ = 0;
    uint32_t irq_status_ = 0;
    uint64_t bytes_read_ = 0;
    uint64_t bytes_written_ = 0;
    uint64_t ops_count_ = 0;
    uint64_t commands_done_ = 0;
    uint32_t descriptor_[32] = {};
};

} // namespace autovsoc
