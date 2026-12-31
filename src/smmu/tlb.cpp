#include "smmu/tlb.h"

#include <algorithm>

#include "smmu/descriptor.h"

namespace autovsoc {

bool Tlb::lookup(uint16_t stream_id, uint64_t iova_page, uint32_t global_gen,
                 uint32_t context_gen, TlbEntry &out) const
{
    for (const TlbEntry &e : entries_) {
        if (e.stream_id == stream_id && e.iova_page == iova_page &&
            e.global_generation == global_gen &&
            e.context_generation == context_gen) {
            hits_++;
            out = e;
            return true;
        }
    }
    misses_++;
    return false;
}

void Tlb::insert(const TlbEntry &entry)
{
    for (TlbEntry &e : entries_) {
        if (e.stream_id == entry.stream_id &&
            e.iova_page == entry.iova_page) {
            e = entry;
            return;
        }
    }
    entries_.push_back(entry);
}

void Tlb::invalidate_all()
{
    entries_.clear();
}

void Tlb::invalidate_stream(uint16_t stream_id)
{
    entries_.erase(
        std::remove_if(entries_.begin(), entries_.end(),
                       [&](const TlbEntry &e) {
                           return e.stream_id == stream_id;
                       }),
        entries_.end());
}

void Tlb::invalidate_range(uint16_t stream_id, uint64_t iova_start,
                           uint64_t pages)
{
    const uint64_t first = iova_start / kSmmuPageSize;
    const uint64_t last = first + pages;
    entries_.erase(
        std::remove_if(entries_.begin(), entries_.end(),
                       [&](const TlbEntry &e) {
                           const uint64_t page = e.iova_page / kSmmuPageSize;
                           return e.stream_id == stream_id &&
                                  page >= first && page < last;
                       }),
        entries_.end());
}

} // namespace autovsoc
