#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

#include "common/dma_channel.h"
#include "infrastructure/soc_address_map.h"
#include "interconnect/address_decoder.h"
#include "interconnect/arbitration_policy.h"
#include "interconnect/burst_splitter.h"
#include "interconnect/dma_initiator.h"
#include "interconnect/post_translation_policy.h"
#include "memory/memory_service.h"

namespace autovsoc {

class DmaFirewallHook {
public:
    virtual ~DmaFirewallHook() = default;
    virtual DmaError check(const DmaRequest &request) = 0;
};

class AllowAllDmaFirewall : public DmaFirewallHook {
public:
    DmaError check(const DmaRequest &) override { return DmaError::Ok; }
};

class DmaSmmuHook {
public:
    virtual ~DmaSmmuHook() = default;
    virtual DmaError translate(const DmaRequest &request, uint64_t address,
                               size_t length, uint64_t &out_address) = 0;
};

class BypassDmaSmmu : public DmaSmmuHook {
public:
    DmaError translate(const DmaRequest &, uint64_t address, size_t,
                       uint64_t &out_address) override
    {
        out_address = address;
        return DmaError::Ok;
    }
};

struct DmaFabricConfig {
    uint32_t max_burst_bytes = 256;
    uint32_t beat_bytes = 16;
    uint32_t max_beats = 16;
    uint32_t per_master_outstanding = 4;  // not enforced (synchronous submit)
    uint32_t per_master_queue = 16;       // per-request burst admission bound
    uint32_t per_target_outstanding = 8;  // per-request per-target bound
    uint32_t total_queue = 256;           // per-request burst admission bound
    double setup_latency_ns = 0.0;
    double link_bytes_per_second = 1e9;
};

struct DmaFabricResult {
    DmaError error = DmaError::Ok;
    uint64_t bytes_completed = 0;
    uint32_t bursts_completed = 0;
    uint32_t bursts_total = 0;
    double queue_wait_ns = 0.0;
    double service_time_ns = 0.0;
    double target_service_ns = 0.0;
    double fabric_transfer_ns = 0.0;
    double total_ns = 0.0;

    bool ok() const { return error == DmaError::Ok; }
};

// Transaction-accurate (not cycle-accurate) SystemC DMA fabric implementing the
// canonical 9-stage ordering with Phase 3 hooks for stages 2-4/6.
// submit() is synchronous per request: stage 8 only builds per-target queues
// for that request and sequences its bursts; ArbitrationPolicy is a standalone
// deterministic WRR primitive, not an end-to-end multi-master contention
// scheduler, and queue_wait_ns is always 0.
// shortcut: no concurrent multi-master queueing, upgrade when contention must
// be modeled.
class DmaFabric {
public:
    DmaFabric(const SocAddressMap &map, MemoryService &memory,
              const DmaFabricConfig &config = {});

    void set_firewall_hook(DmaFirewallHook *hook) { firewall_ = hook; }
    void set_smmu_hook(DmaSmmuHook *hook) { smmu_ = hook; }
    void set_post_translation_policy(PostTranslationPolicy *policy)
    {
        post_policy_ = policy;
    }
    void set_stage_observer(std::function<void(uint32_t)> observer)
    {
        stage_observer_ = std::move(observer);
    }
    ArbitrationPolicy &arbiter() { return arbiter_; }

    DmaFabricResult submit(const DmaRequest &request);
    double fabric_transfer_ns(uint32_t burst_bytes) const;

private:
    const SocAddressMap &map_;
    MemoryService &memory_;
    DmaFabricConfig config_;
    AddressDecoder decoder_;
    BurstSplitter splitter_;
    ArbitrationPolicy arbiter_;
    DmaFirewallHook *firewall_ = nullptr;
    DmaSmmuHook *smmu_ = nullptr;
    PostTranslationPolicy *post_policy_ = nullptr;
    std::function<void(uint32_t)> stage_observer_;
};

} // namespace autovsoc
