#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "interconnect/dma_fabric.h"

namespace autovsoc {

struct DpuPlane {
    bool enable = false;
    uint64_t addr = 0;
    uint32_t width = 0, height = 0, stride = 0;
    uint32_t format = 1; // 0 RGB888, 1 XRGB8888; others explicit unsupported
    uint32_t opacity = 255;
};

// Reduced display processing unit (Phase 8, hardware-local/test-only): one
// output, two planes, nearest-neighbor scaling, RGB888/XRGB8888 composition,
// frame underflow/overflow events, output sink interface.
class DpuIp {
public:
    static constexpr uint32_t kVersion = 0x00010000;
    static constexpr uint32_t kPlanes = 2;
    static constexpr uint32_t kMaxWidth = 1280;
    static constexpr uint32_t kMaxHeight = 720;
    static constexpr uint64_t kMaxFrameBytes = 4ull << 20;

    enum class ErrorCode : uint32_t {
        None = 0,
        UnsupportedFormat = 1,
        BadConfig = 2,
        Underflow = 3,
        Overflow = 4,
        DmaError = 5,
    };

    explicit DpuIp(DmaFabric *fabric = nullptr);

    void set_fabric(DmaFabric *fabric) { fabric_ = fabric; }
    void reset();
    bool configure_output(uint32_t width, uint32_t height, uint32_t stride,
                          std::string *err = nullptr);
    bool set_plane(uint32_t index, const DpuPlane &plane,
                   std::string *err = nullptr);
    void set_output_addr(uint64_t addr) { output_addr_ = addr; }
    void set_background(uint32_t xrgb) { background_ = xrgb; }
    bool commit(std::string *err = nullptr);

    ErrorCode error_code() const { return error_; }
    uint32_t underflow_count() const { return underflow_count_; }
    uint32_t overflow_count() const { return overflow_count_; }
    uint32_t frames_done() const { return frames_done_; }
    uint32_t irq_status() const { return irq_status_; }
    void set_irq_enable(uint32_t mask) { irq_enable_ = mask & 3u; }
    bool irq() const { return (irq_status_ & irq_enable_) != 0; }
    void clear_irq(uint32_t bits) { irq_status_ &= ~(bits & 3u); }
    bool busy() const { return busy_; }
    const std::vector<uint8_t> &last_output() const { return last_output_; }
    std::function<void(const std::vector<uint8_t> &)> on_frame;
    std::function<void()> on_irq_change;

private:
    bool fail(ErrorCode code);
    bool dma_read(uint64_t addr, uint32_t len, std::vector<uint8_t> &out);
    bool dma_write(uint64_t addr, const std::vector<uint8_t> &in);

    DmaFabric *fabric_;
    uint32_t out_w_ = 0, out_h_ = 0, out_stride_ = 0;
    uint64_t output_addr_ = 0;
    uint32_t background_ = 0;
    DpuPlane planes_[kPlanes];
    bool busy_ = false;
    ErrorCode error_ = ErrorCode::None;
    uint32_t underflow_count_ = 0;
    uint32_t overflow_count_ = 0;
    uint32_t frames_done_ = 0;
    uint32_t irq_enable_ = 0;
    uint32_t irq_status_ = 0;
    std::vector<uint8_t> last_output_;
};

} // namespace autovsoc
