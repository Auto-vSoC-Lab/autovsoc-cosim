#include "memory/video_sram.h"

#include <algorithm>
#include <cstring>
#include <utility>
#include <vector>

namespace autovsoc {

VideoSramPool::VideoSramPool(uint64_t base, uint32_t size, uint32_t max_buffers)
    : base_(base),
      size_(size),
      max_buffers_(max_buffers ? max_buffers : kDefaultMaxBuffers),
      storage_(size, 0)
{
    base_ &= ~static_cast<uint64_t>(kAlignment - 1);
}

VideoSramPool::Error VideoSramPool::allocate(uint32_t bytes, uint32_t *id_out,
                                             uint64_t *addr_out)
{
    if (bytes == 0) {
        return Error::InvalidSize;
    }
    if (blocks_.size() >= max_buffers_) {
        return Error::TooManyBuffers;
    }
    if (bytes > size_) {
        return Error::OutOfMemory;
    }
    const uint32_t aligned = (bytes + kAlignment - 1) & ~(kAlignment - 1);
    if (aligned < bytes || aligned > size_ ||
        aligned > size_ - allocated_bytes_) {
        return Error::OutOfMemory;
    }
    // First-fit gap search over sorted offsets keeps allocation deterministic.
    std::vector<std::pair<uint32_t, uint32_t>> used;
    used.reserve(blocks_.size());
    for (const auto &kv : blocks_) {
        used.push_back({kv.second.offset, kv.second.size});
    }
    std::sort(used.begin(), used.end());
    uint32_t candidate = 0;
    for (const auto &u : used) {
        if (candidate + aligned <= u.first) {
            break;
        }
        if (candidate < u.first + u.second) {
            candidate = u.first + u.second;
        }
    }
    if (candidate > size_ || aligned > size_ - candidate) {
        return Error::OutOfMemory;
    }
    uint32_t id = next_id_++;
    if (id == 0) {
        id = next_id_++;
    }
    blocks_[id] = Block{candidate, aligned};
    allocated_bytes_ += aligned;
    if (id_out) {
        *id_out = id;
    }
    if (addr_out) {
        *addr_out = base_ + candidate;
    }
    return Error::Ok;
}

VideoSramPool::Error VideoSramPool::release(uint32_t id)
{
    auto it = blocks_.find(id);
    if (it == blocks_.end()) {
        return Error::InvalidId;
    }
    allocated_bytes_ -= it->second.size;
    blocks_.erase(it);
    return Error::Ok;
}

bool VideoSramPool::resolve(uint32_t id, uint64_t &addr, uint32_t &size) const
{
    auto it = blocks_.find(id);
    if (it == blocks_.end()) {
        return false;
    }
    addr = base_ + it->second.offset;
    size = it->second.size;
    return true;
}

bool VideoSramPool::contains_allocated(uint64_t addr, size_t len) const
{
    if (len == 0 || addr < base_) {
        return false;
    }
    const uint64_t off = addr - base_;
    if (off >= size_ || len > size_ - off) {
        return false;
    }
    for (const auto &kv : blocks_) {
        const Block &b = kv.second;
        if (off >= b.offset && off - b.offset <= b.size &&
            len <= b.size - (off - b.offset)) {
            return true;
        }
    }
    return false;
}

void VideoSramPool::reset()
{
    blocks_.clear();
    allocated_bytes_ = 0;
    next_id_ = 1;
}

bool VideoSramPool::read(uint32_t addr, void *buf, size_t len)
{
    if (!buf || !contains_allocated(addr, len)) {
        return false;
    }
    std::memcpy(buf, storage_.data() + (addr - base_), len);
    return true;
}

bool VideoSramPool::write(uint32_t addr, const void *buf, size_t len)
{
    if (!buf || !contains_allocated(addr, len)) {
        return false;
    }
    std::memcpy(storage_.data() + (addr - base_), buf, len);
    return true;
}

} // namespace autovsoc
