#pragma once

#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <vector>

#include "interconnect/dma_fabric.h"

namespace autovsoc {

struct GpuCommand {
    enum class Op : uint32_t { Copy = 0, Fill = 1, Blit = 2, Compose = 3 };
    Op op = Op::Copy;
    uint32_t format = 1; // 0 RGB888, 1 XRGB8888
    uint64_t src = 0;
    uint64_t dest = 0;
    uint64_t aux = 0;
    uint32_t width = 0, height = 0;
    uint32_t src_stride = 0, dest_stride = 0;
    uint32_t color = 0; // XRGB8888 fill color / blend alpha in low 8 bits
    uint32_t alpha = 255;
    uint32_t token = 0;
};

// Reduced GPU command engine (Phase 8, hardware-local/test-only): copy, fill,
// blit and simple 2D composition over DMA-fabric memory, bounded queue,
// status/IRQ/W1C, explicit errors and reset cancellation.
class GpuIp {
public:
    static constexpr uint32_t kVersion = 0x00010000;
    static constexpr uint32_t kMaxDim = 4096;
    static constexpr uint64_t kMaxFrameBytes = 4ull << 20;

    enum class ErrorCode : uint32_t {
        None = 0,
        UnsupportedOp = 1,
        UnsupportedFormat = 2,
        BadConfig = 3,
        QueueFull = 4,
        DmaError = 5,
        Overflow = 6,
        ResetCancelled = 7,
    };

    explicit GpuIp(DmaFabric *fabric = nullptr, uint32_t queue_depth = 4);

    void set_fabric(DmaFabric *fabric) { fabric_ = fabric; }
    void reset();
    bool submit(const GpuCommand &cmd, std::string *err = nullptr);
    bool step(std::string *err = nullptr);
    bool run_all(std::string *err = nullptr);
    uint32_t pending() const { return static_cast<uint32_t>(queue_.size()); }
    bool busy() const { return busy_; }
    bool done() const { return done_; }
    ErrorCode error_code() const { return error_; }
    uint32_t executed() const { return executed_; }
    uint64_t bytes_moved() const { return bytes_moved_; }
    uint32_t irq_status() const { return irq_status_; }
    void set_irq_enable(uint32_t mask) { irq_enable_ = mask & 3u; }
    bool irq() const { return (irq_status_ & irq_enable_) != 0; }
    void clear_irq(uint32_t bits) { irq_status_ &= ~(bits & 3u); }
    std::function<void()> on_irq_change;

private:
    bool fail(ErrorCode code);
    bool dma_read(uint64_t addr, uint32_t len, std::vector<uint8_t> &out);
    bool dma_write(uint64_t addr, const std::vector<uint8_t> &in);

    DmaFabric *fabric_;
    uint32_t depth_;
    std::deque<GpuCommand> queue_;
    bool busy_ = false;
    bool done_ = false;
    ErrorCode error_ = ErrorCode::None;
    uint32_t irq_enable_ = 0;
    uint32_t irq_status_ = 0;
    uint32_t executed_ = 0;
    uint64_t bytes_moved_ = 0;
};

} // namespace autovsoc
