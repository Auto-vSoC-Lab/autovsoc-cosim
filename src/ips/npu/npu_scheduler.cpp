#include "ips/npu/npu_scheduler.h"

namespace autovsoc {

NpuScheduler::NpuScheduler(uint32_t depth) : depth_(depth ? depth : 4)
{
}

void NpuScheduler::set_depth(uint32_t depth)
{
    if (depth) {
        depth_ = depth;
    }
}

bool NpuScheduler::submit(const NpuCommand &cmd, std::string *err)
{
    if (queue_.size() >= depth_) {
        if (err) {
            *err = "QUEUE_FULL";
        }
        return false;
    }
    queue_.push_back(cmd);
    return true;
}

bool NpuScheduler::pop(NpuCommand &out)
{
    if (queue_.empty()) {
        return false;
    }
    out = queue_.front();
    queue_.pop_front();
    return true;
}

void NpuScheduler::reset()
{
    queue_.clear();
}

} // namespace autovsoc
