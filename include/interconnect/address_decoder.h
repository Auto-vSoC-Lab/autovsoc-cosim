#pragma once

#include <cstdint>
#include <string>

#include "infrastructure/soc_address_map.h"

namespace autovsoc {

struct DecodedAddress {
    bool ok = false;
    const AddressRegion *region = nullptr;
    std::string error;
};

class AddressDecoder {
public:
    explicit AddressDecoder(const SocAddressMap &map) : map_(map) {}

    DecodedAddress decode(uint64_t address, size_t length) const;
    const AddressRegion *region_at(uint64_t address) const
    {
        return map_.find_by_address(address);
    }

private:
    const SocAddressMap &map_;
};

} // namespace autovsoc
