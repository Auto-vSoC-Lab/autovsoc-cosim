#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "common/soc_types.h"
#include "infrastructure/mini_json.h"

namespace autovsoc {

struct AddressRegion {
    std::string id;
    std::string name;
    uint64_t base = 0;
    uint64_t size = 0;
    RegionKind kind = RegionKind::Mmio;
    std::string owner;
    std::string cpu_access;
    std::string dma_access;
    std::string backend;
    std::string security_policy;
    std::string reset_policy;
    std::string mapping_owner;
    std::string qemu_constant;
    uint64_t backend_addr_limit = 0;
};

class SocAddressMap {
public:
    static constexpr uint64_t kAddressLimit = 1ULL << 40;

    bool add_region(const AddressRegion &region, std::string *err = nullptr);
    const AddressRegion *find_by_address(uint64_t addr) const;
    const AddressRegion *find_by_id(const std::string &id) const;
    const AddressRegion *find_by_name(const std::string &name) const;
    const std::vector<AddressRegion> &regions() const
    {
        return regions_;
    }
    bool validate_legacy(std::string *err = nullptr) const;
    std::string dump() const;

    static bool parse_region(const JsonValue &value, AddressRegion &out,
                             std::string *err = nullptr);
    static bool load_manifest(const std::string &path, SocAddressMap &out,
                              std::string *err = nullptr);
    static bool from_json(const JsonValue &root, SocAddressMap &out,
                          std::string *err = nullptr);

private:
    std::vector<AddressRegion> regions_;
};

bool parse_u64_value(const JsonValue *value, uint64_t &out, std::string *err = nullptr);

} // namespace autovsoc
