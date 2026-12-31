#pragma once

#include <cstddef>
#include <cstdint>

#include "common/dma_channel.h"
#include "infrastructure/soc_address_map.h"
#include "interconnect/dma_initiator.h"

namespace autovsoc {

// Stage-6 hook present from Phase 3 (default ALLOW). Phase 4 replaces the
// implementation with PA-region/target permission policy.
class PostTranslationPolicy {
public:
    virtual ~PostTranslationPolicy() = default;
    virtual DmaError check(const AddressRegion &region, const DmaRequest &request,
                           uint64_t address, size_t length) = 0;
};

class AllowAllPostTranslationPolicy : public PostTranslationPolicy {
public:
    DmaError check(const AddressRegion &, const DmaRequest &, uint64_t, size_t) override
    {
        return DmaError::Ok;
    }
};

} // namespace autovsoc
