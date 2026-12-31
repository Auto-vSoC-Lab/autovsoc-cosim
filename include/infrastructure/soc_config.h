#pragma once

#include <cstdint>

#include "common/ip_timing.h"

namespace autovsoc {

// Simulation-model configuration and resource limits. Limits are model
// constraints, not existing hardware ABI guarantees. Environment-provided
// values are validated and clamped to the hard maxima below.
struct SocConfig {
    static constexpr uint32_t kHardMaxDmaChunk = 65536;
    static constexpr uint32_t kHardMaxDim = 4096;
    static constexpr uint32_t kHardMaxStride = 1u << 20;
    static constexpr uint64_t kHardMaxFrameBytes = 16u << 20;
    static constexpr uint64_t kHardMaxPixels = 1u << 20;
    static constexpr uint32_t kHardMaxSipBuf = 65536;

    SimProfile profile = SimProfile::Functional;
    uint32_t dma_chunk = 4096;
    uint32_t isp_max_dim = 256;
    uint32_t isp_max_stride = 1024;
    uint64_t isp_max_frame_bytes = 1u << 20;
    uint64_t isp_max_pixels = 65536;
    uint32_t ldc_max_dim = 256;
    uint32_t ldc_max_stride = 1024;
    uint64_t ldc_max_frame_bytes = 1u << 20;
    uint32_t sip_max_buf = 4096;
    TimingParams isp;
    TimingParams ldc;
    TimingParams sip;
    TimingParams soc;
    bool trace_enabled = false;

    static SocConfig from_env();
};

} // namespace autovsoc
