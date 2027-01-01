#include "interconnect/dma_fabric.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace autovsoc {

namespace {

DmaError map_memory_error(MemoryError error)
{
    switch (error) {
    case MemoryError::Ok: return DmaError::Ok;
    case MemoryError::NullBuffer: return DmaError::NullBuffer;
    case MemoryError::AddressError:
    case MemoryError::Unmapped:
    case MemoryError::LimitExceeded:
        return DmaError::RangeError;
    case MemoryError::PermissionDenied:
    case MemoryError::ReadOnly:
    case MemoryError::Unsupported:
        return DmaError::ConfigError;
    case MemoryError::BackendError:
        return DmaError::BusError;
    }
    return DmaError::BusError;
}

struct DecodedSegment {
    uint64_t address = 0;
    size_t length = 0;
    size_t payload_offset = 0;
    const AddressRegion *region = nullptr;
};

} // namespace

DmaFabric::DmaFabric(const SocAddressMap &map, MemoryService &memory,
                     const DmaFabricConfig &config)
    : map_(map),
      memory_(memory),
      config_(config),
      decoder_(map),
      splitter_(BurstSplitterConfig{config.max_burst_bytes, config.beat_bytes,
                                    config.max_beats})
{
    if (config_.max_burst_bytes == 0) config_.max_burst_bytes = 256;
    if (config_.beat_bytes == 0) config_.beat_bytes = 16;
    if (config_.max_beats == 0) config_.max_beats = 16;
    if (config_.per_master_outstanding == 0) config_.per_master_outstanding = 4;
    if (config_.per_master_queue == 0) config_.per_master_queue = 16;
    if (config_.per_target_outstanding == 0) config_.per_target_outstanding = 8;
    if (config_.total_queue == 0) config_.total_queue = 256;
    if (config_.link_bytes_per_second <= 0.0) {
        config_.link_bytes_per_second = 1e9;
    }
}

double DmaFabric::fabric_transfer_ns(uint32_t burst_bytes) const
{
    if (burst_bytes == 0) {
        return 0.0;
    }
    const double bytes = static_cast<double>(burst_bytes);
    return config_.setup_latency_ns +
           std::ceil(bytes * 1e9 / config_.link_bytes_per_second);
}

DmaFabricResult DmaFabric::submit(const DmaRequest &request)
{
    DmaFabricResult result;
    auto observe = [&](uint32_t stage) {
        if (stage_observer_) {
            stage_observer_(stage);
        }
    };

    // Stage 1: master identity + request validation.
    observe(1);
    if (request.length == 0) {
        return result;
    }
    if (request.payload == nullptr ||
        request.payload_offset > request.payload->size() ||
        request.length > request.payload->size() - request.payload_offset ||
        request.address > UINT64_MAX - request.length) {
        result.error = DmaError::ConfigError;
        return result;
    }
    if (request.command != DmaCommand::Read &&
        request.command != DmaCommand::Write) {
        result.error = DmaError::ConfigError;
        return result;
    }

    // Derive effective access direction from command so callers may leave the
    // default attributes.access_type; every downstream stage sees one view.
    DmaRequest effective = request;
    effective.attributes.access_type =
        effective.command == DmaCommand::Write ? DmaAccessType::Write
                                               : DmaAccessType::Read;

    // Stage 2: pre-translation firewall hook (Phase 3 default ALLOW).
    observe(2);
    if (firewall_ != nullptr) {
        DmaError fe = firewall_->check(effective);
        if (fe != DmaError::Ok) {
            result.error = fe;
            return result;
        }
    }

    // Stage 3: IOVA 4 KiB segmentation.
    observe(3);
    std::vector<DecodedSegment> translated;
    size_t off = request.payload_offset;
    uint64_t addr = request.address;
    size_t remaining = request.length;
    while (remaining != 0) {
        const uint64_t page_left = 4096ull - (addr & 0xfffull);
        const size_t seg_len = static_cast<size_t>(
            std::min<uint64_t>(remaining, page_left));
        DecodedSegment seg;
        seg.address = addr;
        seg.length = seg_len;
        seg.payload_offset = off;
        translated.push_back(seg);
        addr += seg_len;
        off += seg_len;
        remaining -= seg_len;
    }

    // Stage 4: SMMU translation + per-segment permissions (Phase 3 BYPASS).
    observe(4);
    if (smmu_ != nullptr) {
        for (DecodedSegment &seg : translated) {
            uint64_t pa = 0;
            DmaError te = smmu_->translate(effective, seg.address, seg.length, pa);
            if (te != DmaError::Ok) {
                result.error = te;
                return result;
            }
            if (pa > UINT64_MAX - seg.length) {
                result.error = DmaError::RangeError;
                return result;
            }
            seg.address = pa;
        }
    }

    // Stage 5: physical address decode.
    observe(5);
    for (DecodedSegment &seg : translated) {
        DecodedAddress dec = decoder_.decode(seg.address, seg.length);
        if (!dec.ok) {
            result.error = DmaError::RangeError;
            return result;
        }
        seg.region = dec.region;
    }

    // Stage 6: PostTranslationPolicy + physical region/target boundaries.
    observe(6);
    for (const DecodedSegment &seg : translated) {
        if (post_policy_ != nullptr) {
            DmaError pe = post_policy_->check(*seg.region, effective,
                                              seg.address, seg.length);
            if (pe != DmaError::Ok) {
                result.error = pe;
                return result;
            }
        }
    }

    // Stage 7: burst/beat splitting and bounded queue admission.
    observe(7);
    std::vector<DmaBurst> bursts;
    for (const DecodedSegment &seg : translated) {
        auto part = splitter_.split(seg.address, seg.length, request.payload,
                                    seg.payload_offset, request.request_id,
                                    &map_);
        bursts.insert(bursts.end(), part.begin(), part.end());
    }
    result.bursts_total = static_cast<uint32_t>(bursts.size());
    if (bursts.size() > config_.per_master_queue ||
        bursts.size() > config_.total_queue) {
        result.error = DmaError::QueueFull;
        return result;
    }
    std::map<std::string, uint32_t> per_region;
    for (const DmaBurst &b : bursts) {
        if (++per_region[b.region_id] > config_.per_target_outstanding) {
            result.error = DmaError::QueueFull;
            return result;
        }
    }

    // Stage 8: per-target burst queues for this single request + WRR handshake.
    // shortcut: submit() is synchronous per request and this stage sees only
    // one active master, so no multi-master queue contention or wait is
    // modeled; upgrade to a concurrent scheduler when WRR contention is needed.
    observe(8);
    std::map<std::string, std::vector<DmaBurst>> queues;
    for (DmaBurst &b : bursts) {
        queues[b.region_id].push_back(b);
    }
    std::vector<DmaBurst> scheduled;
    for (auto &kv : queues) {
        const AddressRegion *region = map_.find_by_id(kv.first);
        const uint32_t target_id = region
            ? static_cast<uint32_t>(region->base >> 12) : 0u;
        std::vector<DmaBurst> &q = kv.second;
        while (!q.empty()) {
            std::vector<uint16_t> active = {
                effective.attributes.logical_master_id};
            uint16_t granted = effective.attributes.logical_master_id;
            arbiter_.pick(target_id, active, granted);
            scheduled.push_back(q.front());
            q.erase(q.begin());
        }
    }

    // Stage 9: target memory service.
    observe(9);
    for (const DmaBurst &b : scheduled) {
        MemoryRequest mr;
        mr.address = b.address;
        mr.data = b.payload->data() + b.payload_offset;
        mr.length = b.length;
        mr.access = effective.attributes.access_type == DmaAccessType::Write
            ? MemoryAccessType::Write : MemoryAccessType::Read;
        mr.attributes.initiator = MemoryInitiator::Dma;
        mr.attributes.logical_master_id = effective.attributes.logical_master_id;
        mr.attributes.stream_id = effective.attributes.stream_id;
        mr.attributes.security = effective.attributes.security;
        mr.attributes.privilege = effective.attributes.privilege;
        MemoryResult r = effective.command == DmaCommand::Write
            ? memory_.write(mr) : memory_.read(mr);
        result.target_service_ns += r.service_time_ns;
        result.service_time_ns += r.service_time_ns;
        result.fabric_transfer_ns += fabric_transfer_ns(
            static_cast<uint32_t>(b.length));
        result.bytes_completed += r.bytes_completed;
        if (r.error != MemoryError::Ok) {
            result.error = map_memory_error(r.error);
            break;
        }
        if (r.bytes_completed != b.length) {
            result.error = DmaError::BusError;
            break;
        }
        result.bursts_completed++;
    }
    result.queue_wait_ns = 0.0;
    result.total_ns = result.queue_wait_ns + result.fabric_transfer_ns +
                      result.service_time_ns;
    return result;
}

} // namespace autovsoc
