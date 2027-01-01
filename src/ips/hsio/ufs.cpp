#include "ips/hsio/ufs.h"

#include <cstring>

namespace autovsoc {

Ufs::Ufs(uint32_t storage_bytes, uint32_t queue_depth)
    : depth_(queue_depth ? queue_depth : kDefaultQueueDepth),
      image_(storage_bytes ? storage_bytes : 64u * 1024u, 0)
{
    for (uint32_t i = 0; i < image_.size(); ++i) {
        image_[i] = static_cast<uint8_t>((i * 7u + 3u) & 0xffu);
    }
}

void Ufs::reset()
{
    queue_.clear();
    link_ = LinkState::Off;
    error_ = ErrorCode::None;
    error_inject_ = false;
    completed_ = 0;
    bytes_transferred_ = 0;
    // Storage image is persistent across controller reset.
}

bool Ufs::fail(ErrorCode code, std::string *err, const char *msg)
{
    error_ = code;
    if (err) *err = msg;
    return false;
}

bool Ufs::set_link_state(LinkState state, std::string *err)
{
    if (state == LinkState::Hibernated) {
        link_ = state;
        return true;
    }
    if (state == LinkState::Active || state == LinkState::Off) {
        link_ = state;
        return true;
    }
    return fail(ErrorCode::BadConfig, err, "BAD_CONFIG");
}

bool Ufs::submit(const Command &cmd, std::string *err)
{
    if (cmd.op == Op::ExtendedAbort) {
        return fail(ErrorCode::Unsupported, err, "UNSUPPORTED");
    }
    if (queue_.size() >= depth_) {
        error_ = ErrorCode::QueueFull;
        if (err) *err = "QUEUE_FULL";
        return false;
    }
    queue_.push_back(cmd);
    return true;
}

bool Ufs::process_command(const Command &cmd, std::vector<uint8_t> &out,
                          std::string *err)
{
    out.clear();
    if (link_ != LinkState::Active) {
        return fail(ErrorCode::LinkDown, err, "LINK_DOWN");
    }
    if (cmd.inject_timeout) {
        error_ = ErrorCode::Timeout;
        if (err) *err = "TIMEOUT";
        return false;
    }
    if (error_inject_) {
        return fail(ErrorCode::TargetError, err, "TARGET_ERROR");
    }
    switch (cmd.op) {
    case Op::Read:
        if (cmd.offset > image_.size() || cmd.data.size() > image_.size() - cmd.offset) {
            return fail(ErrorCode::TargetError, err, "TARGET_ERROR");
        }
        out.assign(image_.begin() + cmd.offset,
                   image_.begin() + cmd.offset + cmd.data.size());
        bytes_transferred_ += out.size();
        return true;
    case Op::Write:
        if (cmd.offset > image_.size() || cmd.data.size() > image_.size() - cmd.offset) {
            return fail(ErrorCode::TargetError, err, "TARGET_ERROR");
        }
        std::memcpy(image_.data() + cmd.offset, cmd.data.data(), cmd.data.size());
        bytes_transferred_ += cmd.data.size();
        return true;
    case Op::Flush:
    case Op::Query:
        return true;
    case Op::Reset:
        queue_.clear();
        return true;
    case Op::ExtendedAbort:
        return fail(ErrorCode::Unsupported, err, "UNSUPPORTED");
    }
    return fail(ErrorCode::Unsupported, err, "UNSUPPORTED");
}

bool Ufs::process_next(std::vector<uint8_t> &out, std::string *err)
{
    if (queue_.empty()) {
        return true;
    }
    Command cmd = queue_.front();
    queue_.pop_front();
    if (!process_command(cmd, out, err)) {
        return false;
    }
    completed_++;
    error_ = ErrorCode::None;
    return true;
}

bool Ufs::run_all(std::vector<uint8_t> &last_out, std::string *err)
{
    last_out.clear();
    while (!queue_.empty()) {
        if (!process_next(last_out, err)) {
            return false;
        }
    }
    return true;
}

} // namespace autovsoc
