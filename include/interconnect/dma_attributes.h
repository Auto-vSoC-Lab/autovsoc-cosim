#pragma once

#include <cstdint>

#include "common/soc_types.h"

namespace autovsoc {

enum class DmaAccessType { Read, Write };
enum class DmaMemoryAttribute { Normal, Device };

struct DmaAttributes {
    uint16_t logical_master_id = 0;
    uint16_t stream_id = 0;
    uint16_t requester_id = 0;
    uint32_t substream_id = 0;
    SecurityState security = SecurityState::NonSecure;
    PrivilegeLevel privilege = PrivilegeLevel::Privileged;
    uint8_t qos = 0;
    DmaAccessType access_type = DmaAccessType::Read;
    DmaMemoryAttribute memory_attr = DmaMemoryAttribute::Normal;
    uint32_t generation = 0;
};

} // namespace autovsoc
