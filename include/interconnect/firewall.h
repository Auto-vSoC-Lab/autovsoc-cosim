#pragma once

#include <cstdint>
#include <map>
#include <string>

#include "interconnect/dma_fabric.h"
#include "interconnect/post_translation_policy.h"

namespace autovsoc {

// Phase 4 Firewall: stage-2 pre-translation IOVA/master policy and stage-6
// post-translation physical-region policy. Configured rules deny; unspecified
// masters/regions default allow for compatibility.
class Firewall : public DmaFirewallHook, public PostTranslationPolicy {
public:
    struct IovaRange {
        uint64_t base = 0;
        uint64_t size = 0;
    };
    struct RegionPolicy {
        bool allow_write = true;
        bool allow_read = true;
        bool secure_only = false;
    };

    void add_allowed_iova(uint16_t master_id, uint64_t base, uint64_t size);
    void clear_allowed_iova();
    void set_region_policy(const std::string &region_id,
                           const RegionPolicy &policy);

    DmaError check(const DmaRequest &request) override;
    DmaError check(const AddressRegion &region, const DmaRequest &request,
                   uint64_t address, size_t length) override;

private:
    std::map<uint16_t, std::vector<IovaRange>> allowed_iova_;
    std::map<std::string, RegionPolicy> region_policies_;
};

} // namespace autovsoc
