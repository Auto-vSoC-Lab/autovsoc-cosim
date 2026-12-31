#pragma once

#include <cstdint>

namespace autovsoc {

constexpr uint64_t kSmmuPageSize = 4096;
constexpr uint64_t kSmmuAddressLimit = 1ULL << 40;

struct SmmuLeaf {
    bool r = false;
    bool w = false;
    bool user = false;
    bool secure = false;
    bool non_secure = false;
    uint64_t pa_page = 0;
};

// Decode/validate the reduced non-SMMUv3 MMU-L1 descriptors from plan doc 12.
bool decode_table_descriptor(uint64_t raw, uint64_t &next_table_pa);
bool decode_leaf_descriptor(uint64_t raw, SmmuLeaf &out);
uint64_t encode_table_descriptor(uint64_t next_table_pa);
uint64_t encode_leaf_descriptor(uint64_t pa_page, bool r, bool w, bool user,
                                bool secure, bool non_secure);

} // namespace autovsoc
