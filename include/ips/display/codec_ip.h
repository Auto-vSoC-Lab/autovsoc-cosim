#pragma once

#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <vector>

#include "interconnect/dma_fabric.h"

namespace autovsoc {

struct CodecCommand {
    bool encode = true;
    uint32_t format = 0; // 0 = pass-through only
    uint64_t src = 0;
    uint64_t dest = 0;
    uint32_t size = 0;
    uint32_t token = 0;
};

// Reduced video codec (Phase 8, hardware-local/test-only): frame/bitstream
// queue with pass-through backend only; optional/software codecs are not
// mandatory and unsupported formats return explicit errors.
class CodecIp {
public:
    static constexpr uint32_t kVersion = 0x00010000;
    static constexpr uint32_t kMaxFrameBytes = 4u << 20;

    enum class ErrorCode : uint32_t {
        None = 0,
        UnsupportedFormat = 1,
        BadConfig = 2,
        QueueFull = 3,
        DmaError = 4,
    };

    explicit CodecIp(DmaFabric *fabric = nullptr, uint32_t queue_depth = 4);
    void set_fabric(DmaFabric *fabric) { fabric_ = fabric; }
    void reset();
    bool submit(const CodecCommand &cmd, std::string *err = nullptr);
    bool step(std::string *err = nullptr);
    bool run_all(std::string *err = nullptr);
    uint32_t pending() const { return static_cast<uint32_t>(queue_.size()); }
    ErrorCode error_code() const { return error_; }
    uint32_t frames_done() const { return frames_done_; }
    uint32_t last_size() const { return last_size_; }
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
    std::deque<CodecCommand> queue_;
    ErrorCode error_ = ErrorCode::None;
    uint32_t frames_done_ = 0;
    uint32_t last_size_ = 0;
    uint32_t irq_enable_ = 0;
    uint32_t irq_status_ = 0;
};

} // namespace autovsoc
