#pragma once

#include <map>
#include <string>

#include "common/trace.h"
#include "infrastructure/soc_address_map.h"
#include "memory/memory_target.h"

namespace autovsoc {

// Routes 64-bit SystemC memory transactions through SocAddressMap ownership/
// access policy to registered MemoryTargets. No implicit fallback to QEMU RAM.
class MemoryService {
public:
    explicit MemoryService(const SocAddressMap *map = nullptr);

    void set_address_map(const SocAddressMap *map) { map_ = map; }
    void set_trace(TraceSink *trace) { trace_ = trace; }

    bool attach_target(const std::string &region_id, MemoryTarget *target,
                       std::string *err = nullptr);
    bool validate(std::string *err = nullptr) const;

    MemoryResult read(const MemoryRequest &request);
    MemoryResult write(const MemoryRequest &request);

    void set_cache_visibility_mode(const std::string &mode,
                                   std::string *err = nullptr);
    const std::string &cache_visibility_mode() const
    {
        return cache_visibility_mode_;
    }
    bool cache_maintenance_modeled() const { return false; }
    const char *cache_maintenance_policy() const;

private:
    MemoryResult execute(MemoryRequest request, bool is_write);
    bool policy_allows(const AddressRegion &region,
                       const MemoryAttributes &attrs,
                       bool is_write, MemoryError &error) const;

    const SocAddressMap *map_ = nullptr;
    std::map<std::string, MemoryTarget *> targets_;
    TraceSink *trace_ = nullptr;
    std::string cache_visibility_mode_ = "simulation";
};

} // namespace autovsoc
