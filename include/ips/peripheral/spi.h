#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace autovsoc {

// Reduced SPI / Octal-SPI controller (Phase 10, hardware-local/test-only).
class SpiController {
public:
    static constexpr uint32_t kMaxFrameBytes = 4096;

    SpiController();

    bool configure(uint32_t line_count, std::string *err = nullptr);
    uint32_t line_count() const { return lines_; }
    void attach_device(std::function<bool(const std::vector<uint8_t> &,
                                          std::vector<uint8_t> &)> fn)
    {
        device_ = std::move(fn);
    }
    bool transfer(const std::vector<uint8_t> &tx, std::vector<uint8_t> &rx,
                  std::string *err = nullptr);
    uint32_t frames() const { return frames_; }
    void reset();

private:
    uint32_t lines_ = 1;
    std::function<bool(const std::vector<uint8_t> &, std::vector<uint8_t> &)> device_;
    uint32_t frames_ = 0;
};

} // namespace autovsoc
