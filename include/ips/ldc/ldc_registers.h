#pragma once

#include <cstdint>
#include <cstddef>

#include "common/register_access.h"

namespace autovsoc {

class LdcRegisterBank {
public:
    static constexpr uint32_t kIrqDone = 0;
    static constexpr uint32_t kIrqErr = 1;

    static const RegisterDesc *descriptors(size_t &count);

    void reset();
    uint32_t read(uint32_t off) const;
    void write(uint32_t off, uint32_t val);

    uint32_t src_addr = 0;
    uint32_t dest_addr = 0;
    uint32_t src_w = 0;
    uint32_t src_h = 0;
    uint32_t dest_w = 0;
    uint32_t dest_h = 0;
    uint32_t src_stride = 0;
    uint32_t dest_stride = 0;
    uint32_t format = 0;
    uint32_t mode = 0;
    int32_t k1 = 0;
    int32_t k2 = 0;
    uint32_t status = 0;
};

} // namespace autovsoc
