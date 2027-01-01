#include "ips/display/slc.h"

namespace autovsoc {

Slc::Slc(uint32_t lines) : lines_(lines ? lines : kDefaultLines)
{
    reset();
}

void Slc::configure(uint32_t lines, uint32_t line_bytes)
{
    if (lines) lines_ = lines;
    if (line_bytes) line_bytes_ = line_bytes;
    invalidate();
    reset();
}

bool Slc::lookup(uint64_t addr, uint32_t bytes, bool is_write)
{
    if (is_write) writes_++;
    bytes_served_ += bytes;
    const uint64_t line = addr / line_bytes_;
    const uint64_t set = line % lines_;
    const uint64_t tag = line / lines_;
    auto it = tags_.find(set);
    if (it != tags_.end() && it->second == tag) {
        hits_++;
        return true;
    }
    misses_++;
    tags_[set] = tag;
    return false;
}

void Slc::invalidate()
{
    tags_.clear();
}

void Slc::reset()
{
    hits_ = misses_ = writes_ = bytes_served_ = 0;
    tags_.clear();
}

} // namespace autovsoc
