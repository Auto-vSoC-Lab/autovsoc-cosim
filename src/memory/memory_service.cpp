#include "memory/memory_service.h"

#include "memory/qemu_ram_backend.h"

namespace autovsoc {

MemoryService::MemoryService(const SocAddressMap *map) : map_(map)
{
}

bool MemoryService::attach_target(const std::string &region_id,
                                  MemoryTarget *target, std::string *err)
{
    if (target == nullptr) {
        if (err) *err = "null memory target";
        return false;
    }
    if (targets_.count(region_id)) {
        if (err) *err = "duplicate backing for region " + region_id;
        return false;
    }
    if (map_ != nullptr && map_->find_by_id(region_id) == nullptr) {
        if (err) *err = "unknown region " + region_id;
        return false;
    }
    targets_[region_id] = target;
    return true;
}

bool MemoryService::validate(std::string *err) const
{
    if (map_ != nullptr) {
        for (const AddressRegion &r : map_->regions()) {
            if (r.backend == "qemu_ram") {
                if (r.base > UINT64_MAX - r.size ||
                    r.base + r.size > QemuRamBackend::kBackendLimit) {
                    if (err) {
                        *err = "region " + r.id +
                               " exceeds QEMU backend 4 GiB capability";
                    }
                    return false;
                }
            }
        }
    }
    if (cache_visibility_mode_ != "simulation" &&
        cache_visibility_mode_ != "hardware_oriented") {
        if (err) *err = "invalid cache visibility mode";
        return false;
    }
    return true;
}

void MemoryService::set_cache_visibility_mode(const std::string &mode,
                                              std::string *err)
{
    if (mode != "simulation" && mode != "hardware_oriented") {
        if (err) *err = "cache visibility mode must be simulation or hardware_oriented";
        return;
    }
    cache_visibility_mode_ = mode;
}

const char *MemoryService::cache_maintenance_policy() const
{
    if (cache_visibility_mode_ == "hardware_oriented") {
        return "hardware_oriented: software non-cacheable mapping or cache clean/invalidate required; operations not modeled by this memory target, no hardware coherency claim";
    }
    return "simulation: QEMU backend memory semantics; no hardware cache coherency claim";
}

bool MemoryService::policy_allows(const AddressRegion &region,
                                  const MemoryAttributes &attrs, bool is_write,
                                  MemoryError &error) const
{
    const std::string &mode = attrs.initiator == MemoryInitiator::Cpu
        ? region.cpu_access : region.dma_access;
    if (mode == "none") {
        error = MemoryError::PermissionDenied;
        return false;
    }
    if (is_write && mode == "ro") {
        error = MemoryError::ReadOnly;
        return false;
    }
    if (!is_write && mode == "wo") {
        error = MemoryError::PermissionDenied;
        return false;
    }
    if (mode != "rw" && mode != "ro" && mode != "wo" && mode != "exec") {
        error = MemoryError::PermissionDenied;
        return false;
    }
    if (region.security_policy == "secure" &&
        attrs.security != SecurityState::Secure) {
        error = MemoryError::PermissionDenied;
        return false;
    }
    return true;
}

MemoryResult MemoryService::read(const MemoryRequest &request)
{
    MemoryRequest req = request;
    req.access = MemoryAccessType::Read;
    return execute(req, false);
}

MemoryResult MemoryService::write(const MemoryRequest &request)
{
    MemoryRequest req = request;
    req.access = MemoryAccessType::Write;
    return execute(req, true);
}

MemoryResult MemoryService::execute(MemoryRequest request, bool is_write)
{
    MemoryResult result;
    if (map_ == nullptr) {
        result.error = MemoryError::Unmapped;
        return result;
    }
    if (request.length == 0) {
        return result;
    }
    if (request.data == nullptr) {
        result.error = MemoryError::NullBuffer;
        return result;
    }
    const AddressRegion *region = map_->find_by_address(request.address);
    if (region == nullptr) {
        result.error = MemoryError::Unmapped;
        return result;
    }
    if (!memory_range_within(request.address, request.length, region->base,
                             region->size)) {
        result.error = MemoryError::AddressError;
        return result;
    }
    MemoryError policy_error = MemoryError::Ok;
    if (!policy_allows(*region, request.attributes, is_write, policy_error)) {
        result.error = policy_error;
        return result;
    }
    auto it = targets_.find(region->id);
    if (it == targets_.end() || it->second == nullptr) {
        result.error = MemoryError::Unmapped;
        return result;
    }
    result = is_write ? it->second->write(request) : it->second->read(request);
    if (trace_ != nullptr && trace_->enabled()) {
        TraceRecord rec;
        rec.event = is_write ? TraceEvent::MemWrite : TraceEvent::MemRead;
        rec.ip = it->second->name();
        rec.generation = request.attributes.logical_master_id;
        rec.op = request.attributes.stream_id;
        rec.addr = request.address;
        rec.bytes = static_cast<uint32_t>(result.bytes_completed);
        rec.result = static_cast<uint32_t>(result.error);
        trace_->emit(rec);
    }
    return result;
}

} // namespace autovsoc
