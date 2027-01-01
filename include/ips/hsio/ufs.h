#pragma once

#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace autovsoc {

// Reduced UFS host controller + memory-backed storage target (Phase 10,
// hardware-local/test-only): queue depth 4 default, basic read/write/flush/
// query/status/reset/error injection, M-PHY protocol-level link state.
class Ufs {
public:
    static constexpr uint32_t kVersion = 0x00010000;
    static constexpr uint32_t kDefaultQueueDepth = 4;
    static constexpr uint16_t kMasterId = 11;
    static constexpr uint16_t kStreamId = 0x0a0;

    enum class LinkState { Off, Active, Hibernated };
    enum class Op { Read, Write, Flush, Query, Reset, ExtendedAbort };
    enum class ErrorCode {
        None = 0,
        BadConfig,
        QueueFull,
        LinkDown,
        TargetError,
        Timeout,
        Unsupported,
    };

    struct Command {
        Op op = Op::Query;
        uint32_t offset = 0;
        std::vector<uint8_t> data;
        bool inject_timeout = false;
    };

    explicit Ufs(uint32_t storage_bytes = 64u * 1024u,
                 uint32_t queue_depth = kDefaultQueueDepth);

    bool set_link_state(LinkState state, std::string *err = nullptr);
    LinkState link_state() const { return link_; }
    void inject_error(bool enable) { error_inject_ = enable; }
    bool submit(const Command &cmd, std::string *err = nullptr);
    bool process_next(std::vector<uint8_t> &out, std::string *err = nullptr);
    bool run_all(std::vector<uint8_t> &last_out, std::string *err = nullptr);
    uint32_t pending() const { return static_cast<uint32_t>(queue_.size()); }
    uint32_t queue_depth() const { return depth_; }
    ErrorCode error_code() const { return error_; }
    uint32_t completed() const { return completed_; }
    uint64_t bytes_transferred() const { return bytes_transferred_; }
    uint32_t image_bytes() const { return static_cast<uint32_t>(image_.size()); }
    void reset();

private:
    bool fail(ErrorCode code, std::string *err, const char *msg);
    bool process_command(const Command &cmd, std::vector<uint8_t> &out,
                         std::string *err);

    uint32_t depth_;
    std::vector<uint8_t> image_;
    // Small deterministic pattern so "known image" content is non-trivial.
    std::deque<Command> queue_;
    LinkState link_ = LinkState::Off;
    ErrorCode error_ = ErrorCode::None;
    bool error_inject_ = false;
    uint32_t completed_ = 0;
    uint64_t bytes_transferred_ = 0;
};

} // namespace autovsoc
