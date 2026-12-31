#include "smmu/descriptor.h"

namespace autovsoc {

namespace {
constexpr uint64_t kBitValid = 1ULL << 0;
constexpr uint64_t kBitTable = 1ULL << 1;
constexpr uint64_t kBitR = 1ULL << 2;
constexpr uint64_t kBitW = 1ULL << 3;
constexpr uint64_t kBitU = 1ULL << 4;
constexpr uint64_t kBitS = 1ULL << 5;
constexpr uint64_t kBitNS = 1ULL << 6;
constexpr uint64_t kReservedLowTable = 0xffcULL;   // bits [11:2]
constexpr uint64_t kReservedLowLeaf = 0xf80ULL;    // bits [11:7]
constexpr uint64_t kOaMask = ((1ULL << 28) - 1ULL) << 12; // bits [39:12]
constexpr uint64_t kReservedHigh = ~((1ULL << 40) - 1ULL); // bits [63:40]
} // namespace

bool decode_table_descriptor(uint64_t raw, uint64_t &next_table_pa)
{
    if ((raw & kBitValid) == 0 || (raw & kBitTable) == 0) {
        return false;
    }
    if ((raw & kReservedLowTable) != 0 || (raw & kReservedHigh) != 0) {
        return false;
    }
    next_table_pa = raw & kOaMask;
    return next_table_pa < kSmmuAddressLimit;
}

bool decode_leaf_descriptor(uint64_t raw, SmmuLeaf &out)
{
    if ((raw & kBitValid) == 0 || (raw & kBitTable) != 0) {
        return false;
    }
    if ((raw & kReservedLowLeaf) != 0 || (raw & kReservedHigh) != 0) {
        return false;
    }
    out.r = (raw & kBitR) != 0;
    out.w = (raw & kBitW) != 0;
    if (out.w && !out.r) {
        return false;
    }
    out.user = (raw & kBitU) != 0;
    out.secure = (raw & kBitS) != 0;
    out.non_secure = (raw & kBitNS) != 0;
    out.pa_page = raw & kOaMask;
    return out.pa_page < kSmmuAddressLimit;
}

uint64_t encode_table_descriptor(uint64_t next_table_pa)
{
    return kBitValid | kBitTable | (next_table_pa & kOaMask);
}

uint64_t encode_leaf_descriptor(uint64_t pa_page, bool r, bool w, bool user,
                                bool secure, bool non_secure)
{
    uint64_t raw = kBitValid | (pa_page & kOaMask);
    if (r) raw |= kBitR;
    if (w) raw |= kBitW;
    if (user) raw |= kBitU;
    if (secure) raw |= kBitS;
    if (non_secure) raw |= kBitNS;
    return raw;
}

} // namespace autovsoc
