#include "ips/display/edp_ctrl.h"

namespace autovsoc {

EdpCtrl::EdpCtrl()
{
    reset();
}

void EdpCtrl::reset()
{
    state_ = LinkState::Off;
    error_ = ErrorCode::None;
    width_ = height_ = refresh_hz_ = 0;
    frames_sent_ = 0;
    training_steps_ = 0;
}

bool EdpCtrl::fail(ErrorCode code, std::string *err, const char *msg)
{
    error_ = code;
    if (err) *err = msg;
    return false;
}

void EdpCtrl::power_on()
{
    if (state_ == LinkState::Off) {
        state_ = LinkState::Detect;
        error_ = ErrorCode::None;
    }
}

void EdpCtrl::power_off()
{
    state_ = LinkState::Off;
    training_steps_ = 0;
}

bool EdpCtrl::start_training(std::string *err)
{
    if (state_ != LinkState::Detect && state_ != LinkState::Failed &&
        state_ != LinkState::Trained) {
        return fail(ErrorCode::InvalidState, err, "INVALID_STATE");
    }
    state_ = LinkState::Training;
    training_steps_ = 0;
    error_ = ErrorCode::None;
    return true;
}

bool EdpCtrl::training_step(std::string *err)
{
    if (state_ != LinkState::Training) {
        return fail(ErrorCode::InvalidState, err, "INVALID_STATE");
    }
    training_steps_++;
    if (training_steps_ >= 3) {
        state_ = LinkState::Trained;
        error_ = ErrorCode::None;
    }
    return true;
}

bool EdpCtrl::link_reset(std::string *err)
{
    (void)err;
    state_ = LinkState::Detect;
    training_steps_ = 0;
    error_ = ErrorCode::None;
    return true;
}

bool EdpCtrl::configure_mode(uint32_t width, uint32_t height,
                             uint32_t refresh_hz, std::string *err)
{
    if (width == 0 || height == 0 || width > 4096 || height > 4096 ||
        refresh_hz == 0 || refresh_hz > 240) {
        return fail(ErrorCode::BadConfig, err, "BAD_CONFIG");
    }
    width_ = width;
    height_ = height;
    refresh_hz_ = refresh_hz;
    error_ = ErrorCode::None;
    return true;
}

bool EdpCtrl::send_frame(const std::vector<uint8_t> &frame, std::string *err)
{
    if (state_ != LinkState::Trained) {
        return fail(ErrorCode::LinkDown, err, "LINK_DOWN");
    }
    if (frame.empty() || frame.size() > kMaxFrameBytes) {
        return fail(ErrorCode::FrameTooLarge, err, "FRAME_TOO_LARGE");
    }
    frames_sent_++;
    return true;
}

} // namespace autovsoc
