#pragma once

#include <cstdint>
#include <cstddef>

#include "common/register_access.h"

namespace autovsoc {

class IspRegisterBank {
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
    uint32_t src_stride = 0;
    uint32_t dest_stride = 0;
    uint32_t src_format = 0;
    uint32_t dest_format = 0;
    uint32_t config = 0;
    uint32_t status = 0;
};

} // namespace autovsoc
