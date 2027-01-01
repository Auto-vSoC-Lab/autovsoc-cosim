#include "ips/display/dsc_ip.h"

#include <algorithm>

namespace autovsoc {

DscIp::DscIp()
{
    reset();
}

void DscIp::reset()
{
    state_ = State::Idle;
    error_ = ErrorCode::None;
    width_ = height_ = bpp_ = 0;
    packet_bytes_ = 0;
    packets_last_ = 0;
}

bool DscIp::fail(ErrorCode code, std::string *err, const char *msg)
{
    error_ = code;
    state_ = State::Error;
    if (err) *err = msg;
    return false;
}

bool DscIp::configure(uint32_t width, uint32_t height, uint32_t bits_per_pixel,
                      std::string *err)
{
    if (width == 0 || height == 0 || width > 4096 || height > 4096 ||
        bits_per_pixel < 1 || bits_per_pixel > 16) {
        return fail(ErrorCode::BadConfig, err, "BAD_CONFIG");
    }
    width_ = width;
    height_ = height;
    bpp_ = bits_per_pixel;
    const uint64_t bytes =
        (static_cast<uint64_t>(width) * height * bits_per_pixel + 7) / 8;
    if (bytes == 0 || bytes > kMaxInputBytes) {
        return fail(ErrorCode::Unsupported, err, "UNSUPPORTED");
    }
    packet_bytes_ = static_cast<uint32_t>(
        (bytes + 63) / 64) * 64u;
    state_ = State::Configured;
    error_ = ErrorCode::None;
    return true;
}

bool DscIp::encode(const std::vector<uint8_t> &in, std::vector<uint8_t> &out,
                   std::string *err)
{
    if (state_ != State::Configured) {
        return fail(ErrorCode::StateError, err, "STATE_ERROR");
    }
    if (in.empty() || in.size() > kMaxInputBytes) {
        return fail(ErrorCode::BadInput, err, "BAD_INPUT");
    }
    state_ = State::Busy;
    out = in; // functional pass-through; packet size abstraction reported
    out.resize(std::max<size_t>(out.size(), packet_bytes_), 0);
    packets_last_ = static_cast<uint32_t>((in.size() + 63) / 64);
    state_ = State::Configured;
    error_ = ErrorCode::None;
    return true;
}

bool DscIp::decode(const std::vector<uint8_t> &in, std::vector<uint8_t> &out,
                   std::string *err)
{
    if (state_ != State::Configured) {
        return fail(ErrorCode::StateError, err, "STATE_ERROR");
    }
    const uint64_t expected =
        (static_cast<uint64_t>(width_) * height_ * bpp_ + 7) / 8;
    if (in.size() < expected) {
        return fail(ErrorCode::BadInput, err, "BAD_INPUT");
    }
    state_ = State::Busy;
    out.assign(in.begin(), in.begin() + static_cast<size_t>(expected));
    packets_last_ = static_cast<uint32_t>((expected + 63) / 64);
    state_ = State::Configured;
    error_ = ErrorCode::None;
    return true;
}

} // namespace autovsoc
