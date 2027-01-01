#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace autovsoc {

// Reduced DSC (Phase 8, hardware-local/test-only): functional packet-size /
// pass-through encode-decode abstraction with explicit state machine.
class DscIp {
public:
    enum class State { Idle, Configured, Busy, Error };
    enum class ErrorCode { None, BadConfig, Unsupported, BadInput, StateError };

    static constexpr uint32_t kVersion = 0x00010000;
    static constexpr uint32_t kMaxInputBytes = 4u << 20;

    DscIp();

    bool configure(uint32_t width, uint32_t height, uint32_t bits_per_pixel,
                   std::string *err = nullptr);
    bool encode(const std::vector<uint8_t> &in, std::vector<uint8_t> &out,
                std::string *err = nullptr);
    bool decode(const std::vector<uint8_t> &in, std::vector<uint8_t> &out,
                std::string *err = nullptr);
    void reset();
    State state() const { return state_; }
    ErrorCode error_code() const { return error_; }
    uint32_t packets_last() const { return packets_last_; }
    uint32_t configured_packet_bytes() const { return packet_bytes_; }

private:
    bool fail(ErrorCode code, std::string *err, const char *msg);
    State state_ = State::Idle;
    ErrorCode error_ = ErrorCode::None;
    uint32_t width_ = 0, height_ = 0, bpp_ = 0;
    uint32_t packet_bytes_ = 0;
    uint32_t packets_last_ = 0;
};

} // namespace autovsoc
