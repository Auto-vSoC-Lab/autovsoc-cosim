#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace autovsoc {

// Reduced eDP controller / PHY link abstraction (Phase 8, hardware-local):
// Detect -> Training -> Trained / Failed link states, mode configuration and
// frame handoff only when trained.
class EdpCtrl {
public:
    enum class LinkState { Off, Detect, Training, Trained, Failed };
    enum class ErrorCode { None, BadConfig, InvalidState, LinkDown, FrameTooLarge };

    static constexpr uint32_t kVersion = 0x00010000;
    static constexpr uint32_t kMaxFrameBytes = 4u << 20;

    EdpCtrl();

    void power_on();
    void power_off();
    bool start_training(std::string *err = nullptr);
    bool training_step(std::string *err = nullptr); // advances one phase
    bool link_reset(std::string *err = nullptr);
    bool configure_mode(uint32_t width, uint32_t height, uint32_t refresh_hz,
                        std::string *err = nullptr);
    bool send_frame(const std::vector<uint8_t> &frame, std::string *err = nullptr);
    void reset();

    LinkState link_state() const { return state_; }
    ErrorCode error_code() const { return error_; }
    uint32_t width() const { return width_; }
    uint32_t height() const { return height_; }
    uint32_t refresh_hz() const { return refresh_hz_; }
    uint32_t frames_sent() const { return frames_sent_; }
    uint32_t training_steps() const { return training_steps_; }

private:
    bool fail(ErrorCode code, std::string *err, const char *msg);

    LinkState state_ = LinkState::Off;
    ErrorCode error_ = ErrorCode::None;
    uint32_t width_ = 0, height_ = 0, refresh_hz_ = 0;
    uint32_t frames_sent_ = 0;
    uint32_t training_steps_ = 0;
};

} // namespace autovsoc
