#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "infrastructure/soc_address_map.h"

namespace autovsoc {

struct ProxyManifestEntry {
    uint32_t group_id = 0;
    std::string name;
    uint32_t rp_device_id = 0;
    std::string region_id;
    std::string owner;
    uint32_t irq_aggregator_id = 0;
    std::string reset_domain;
    std::string qtest_group;
};

class ProxyManifest {
public:
    bool add_entry(const ProxyManifestEntry &entry, const SocAddressMap &map,
                   std::string *err = nullptr);
    bool load(const std::string &path, const SocAddressMap &map,
              std::string *err = nullptr);
    const ProxyManifestEntry *find(uint32_t group_id) const;
    const std::vector<ProxyManifestEntry> &entries() const
    {
        return entries_;
    }
    std::string dump() const;

private:
    std::vector<ProxyManifestEntry> entries_;
};

} // namespace autovsoc
