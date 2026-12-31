#include "interconnect/firewall.h"

#include "memory/memory_target.h"

namespace autovsoc {

void Firewall::add_allowed_iova(uint16_t master_id, uint64_t base,
                                uint64_t size)
{
    allowed_iova_[master_id].push_back({base, size});
}

void Firewall::clear_allowed_iova()
{
    allowed_iova_.clear();
}

void Firewall::set_region_policy(const std::string &region_id,
                                 const RegionPolicy &policy)
{
    region_policies_[region_id] = policy;
}

DmaError Firewall::check(const DmaRequest &request)
{
    auto it = allowed_iova_.find(request.attributes.logical_master_id);
    if (it != allowed_iova_.end()) {
        bool allowed = false;
        for (const IovaRange &r : it->second) {
            if (memory_range_within(request.address, request.length, r.base,
                                    r.size)) {
                allowed = true;
                break;
            }
        }
        if (!allowed) {
            return DmaError::ConfigError;
        }
    }
    return DmaError::Ok;
}

DmaError Firewall::check(const AddressRegion &region,
                         const DmaRequest &request, uint64_t, size_t)
{
    auto it = region_policies_.find(region.id);
    if (it == region_policies_.end()) {
        return DmaError::Ok;
    }
    const RegionPolicy &p = it->second;
    if (request.command == DmaCommand::Write && !p.allow_write) {
        return DmaError::ConfigError;
    }
    if (request.command == DmaCommand::Read && !p.allow_read) {
        return DmaError::ConfigError;
    }
    if (p.secure_only &&
        request.attributes.security != SecurityState::Secure) {
        return DmaError::ConfigError;
    }
    return DmaError::Ok;
}

} // namespace autovsoc
