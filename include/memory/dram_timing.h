#pragma once

#include <cstdint>

namespace autovsoc {

struct DramTimingConfig {
    uint32_t controller_count = 1;
    uint32_t channels = 1;
    uint32_t banks_per_channel = 4;
    uint32_t bus_width_bits = 128;
    double read_cmd_ns = 12.0;
    double write_cmd_ns = 10.0;
    double activate_ns = 14.0;
    double precharge_ns = 14.0;
    double row_active_min_ns = 32.0;
    double write_recovery_ns = 12.0;
    double bandwidth_bytes_per_second = 8e9;
    uint32_t queue_depth = 16;
};

} // namespace autovsoc
