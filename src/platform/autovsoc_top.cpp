#include "platform/autovsoc_top.h"

#include <sstream>

#include "infrastructure/device_map.h"
#include "infrastructure/soc_config_loader.h"

namespace autovsoc {

bool AutoVSocTop::initialize(const std::string &config_path,
                             const std::string &map_path,
                             const std::string &ip_manifest_path,
                             std::string *err)
{
    std::string local_err;
    if (!load_soc_config(config_path, config, &local_err)) {
        if (err) *err = local_err;
        return false;
    }
    if (!SocAddressMap::load_manifest(map_path, address_map, &local_err)) {
        if (err) *err = local_err;
        return false;
    }
    if (!address_map.validate_legacy(&local_err)) {
        if (err) *err = local_err;
        return false;
    }
    if (!devices.add_legacy_devices(&local_err)) {
        if (err) *err = local_err;
        return false;
    }
    if (!proxies.load(ip_manifest_path, address_map, &local_err)) {
        if (err) *err = local_err;
        return false;
    }
    for (const ProxyManifestEntry &p : proxies.entries()) {
        DeviceEntry d;
        d.device_id = p.rp_device_id;
        d.name = p.name;
        d.region_id = p.region_id;
        d.owner = p.owner;
        d.legacy = false;
        if (!devices.add_device(d, &local_err)) {
            if (err) *err = local_err;
            return false;
        }
    }
    const AddressRegion *dram = address_map.find_by_id("dram");
    if (dram && dram->size != config.dram_bytes) {
        if (err) {
            *err = "config memory.dram_bytes does not match manifest dram size";
        }
        return false;
    }
    memory_service.set_address_map(&address_map);
    memory_service.set_cache_visibility_mode(config.cache_visibility_mode,
                                             &local_err);
    if (!local_err.empty()) {
        if (err) *err = local_err;
        return false;
    }
    if (!memory_service.validate(&local_err)) {
        if (err) *err = local_err;
        return false;
    }
    return validate(err);
}

bool AutoVSocTop::initialize_defaults(std::string *err)
{
    return initialize("configs/compact.json", "configs/soc_address_map.json",
                      "configs/ip_manifest.json", err);
}

bool AutoVSocTop::validate(std::string *err) const
{
    return validate_soc_config(config, err);
}

std::string AutoVSocTop::dump() const
{
    std::ostringstream ss;
    ss << "=== config ===\n" << dump_soc_config(config)
       << "=== address map ===\n" << address_map.dump()
       << "=== proxy manifest ===\n" << proxies.dump();
    return ss.str();
}

} // namespace autovsoc
