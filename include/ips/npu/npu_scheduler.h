#pragma once

#include <cstdint>
#include <deque>
#include <string>

namespace autovsoc {

struct NpuCommand {
    uint32_t opcode = 0;
    uint32_t dtype = 0;
    uint64_t src_addr = 0;
    uint64_t dest_addr = 0;
    uint64_t weights_addr = 0;
    uint64_t aux_addr = 0;
    uint32_t m = 0, n = 0, k = 0;
    uint32_t h = 0, w = 0, c = 0, oc = 0;
    uint32_t stride = 1, pad = 0;
    uint32_t count = 0;
    uint16_t stream_id = 0;
    uint16_t context_id = 0;
    uint32_t token = 0;
};

// Bounded NPU command/descriptor queue (Phase 8). Queue full is an explicit
// error; no silent overwrite/drop.
class NpuScheduler {
public:
    explicit NpuScheduler(uint32_t depth = 4);

    void set_depth(uint32_t depth);
    uint32_t depth() const { return depth_; }
    bool submit(const NpuCommand &cmd, std::string *err = nullptr);
    bool pop(NpuCommand &out);
    bool empty() const { return queue_.empty(); }
    uint32_t pending() const { return static_cast<uint32_t>(queue_.size()); }
    bool full() const { return queue_.size() >= depth_; }
    void reset();

private:
    uint32_t depth_;
    std::deque<NpuCommand> queue_;
};

} // namespace autovsoc
