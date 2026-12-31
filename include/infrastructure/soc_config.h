#pragma once

#include <cstdint>
#include <string>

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

    // Phase 1 platform configuration fields (defaults preserve legacy behavior).
    std::string platform_preset = "compact";
    std::string cache_visibility_mode = "simulation";
    uint64_t dram_bytes = 1ULL << 30;
    uint32_t dram_controller_count = 1;
    uint32_t fabric_max_burst_bytes = 256;
    uint32_t fabric_max_outstanding = 16;
    uint32_t fabric_queue_depth = 256;
    std::string fabric_arbiter = "wrr";
    uint32_t smmu_page_size = 4096;
    uint32_t video_camera_inputs = 2;
    uint32_t video_max_width = 1280;
    uint32_t video_max_height = 720;
    uint32_t npu_lanes = 4;
    uint32_t npu_local_sram_bytes = 1u << 20;

    static SocConfig from_env();
};

} // namespace autovsoc
