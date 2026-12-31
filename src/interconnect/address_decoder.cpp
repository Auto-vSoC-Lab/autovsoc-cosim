#include "interconnect/address_decoder.h"

#include "memory/memory_target.h"

namespace autovsoc {

DecodedAddress AddressDecoder::decode(uint64_t address, size_t length) const
{
    DecodedAddress out;
    const AddressRegion *region = map_.find_by_address(address);
    if (region == nullptr) {
        out.error = "unmapped address";
        return out;
    }
    if (length > 0 &&
        !memory_range_within(address, length, region->base, region->size)) {
        out.error = "request crosses region boundary";
        return out;
    }
    out.ok = true;
    out.region = region;
    return out;
}

} // namespace autovsoc
