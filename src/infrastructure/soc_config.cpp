#include "infrastructure/soc_config.h"

#include <cerrno>
#include <cctype>
#include <cstdlib>
#include <cstring>

namespace autovsoc {

namespace {

uint64_t clamp_u64(uint64_t v, uint64_t lo, uint64_t hi)
{
    if (v < lo) {
        return lo;
    }
    if (v > hi) {
        return hi;
    }
    return v;
}

// Strict unsigned integer parse: rejects negative values, trailing
// characters and overflow; returns def on any invalid input.
uint64_t env_u64(const char *name, uint64_t def)
{
    const char *v = std::getenv(name);
    if (!v || !*v) {
        return def;
    }
    const char *p = v;
    while (*p && std::isspace(static_cast<unsigned char>(*p))) {
        ++p;
    }
    if (*p == '-') {
        return def;
    }
    errno = 0;
    char *end = nullptr;
    const unsigned long long x = std::strtoull(p, &end, 0);
    if (end == p || errno == ERANGE) {
        return def;
    }
    while (*end && std::isspace(static_cast<unsigned char>(*end))) {
        ++end;
    }
    if (*end != '\0') {
        return def;
    }
    return static_cast<uint64_t>(x);
}

bool env_bool(const char *name, bool def)
{
    const char *v = std::getenv(name);
    if (!v || !*v) {
        return def;
    }
    if (std::strcmp(v, "0") == 0 || std::strcmp(v, "false") == 0 ||
        std::strcmp(v, "FALSE") == 0 || std::strcmp(v, "off") == 0 ||
        std::strcmp(v, "no") == 0) {
        return false;
    }
    return true;
}

void apply_timed_estimates(TimingParams &p)
{
    // Simulation-model estimates only (TBD for real hardware).
    p.setup_ns = 100.0;
    p.dma_fixed_ns = 50.0;
    p.dma_bytes_per_sec = 1e9;
    p.process_work_units_per_sec = 5e6;
    p.completion_ns = 50.0;
    p.reg_access_ns = 10.0;
}

} // namespace

SocConfig SocConfig::from_env()
{
    SocConfig c;
    const char *profile = std::getenv("AUTOVSOC_PROFILE");
    if (profile && std::strcmp(profile, "timed") == 0) {
        c.profile = SimProfile::Timed;
        apply_timed_estimates(c.isp);
        apply_timed_estimates(c.ldc);
        apply_timed_estimates(c.sip);
        apply_timed_estimates(c.soc);
    }
    c.trace_enabled = env_bool("AUTOVSOC_TRACE", false);

    c.dma_chunk = static_cast<uint32_t>(clamp_u64(
        env_u64("AUTOVSOC_DMA_CHUNK", c.dma_chunk), 1,
        kHardMaxDmaChunk));
    c.isp_max_dim = static_cast<uint32_t>(clamp_u64(
        env_u64("AUTOVSOC_ISP_MAX_DIM", c.isp_max_dim), 1, kHardMaxDim));
    c.isp_max_stride = static_cast<uint32_t>(clamp_u64(
        env_u64("AUTOVSOC_ISP_MAX_STRIDE", c.isp_max_stride), 1,
        kHardMaxStride));
    c.isp_max_frame_bytes = clamp_u64(
        env_u64("AUTOVSOC_ISP_MAX_FRAME_BYTES", c.isp_max_frame_bytes), 1,
        kHardMaxFrameBytes);
    c.isp_max_pixels = clamp_u64(
        env_u64("AUTOVSOC_ISP_MAX_PIXELS", c.isp_max_pixels), 1,
        kHardMaxPixels);
    c.ldc_max_dim = static_cast<uint32_t>(clamp_u64(
        env_u64("AUTOVSOC_LDC_MAX_DIM", c.ldc_max_dim), 1, kHardMaxDim));
    c.ldc_max_stride = static_cast<uint32_t>(clamp_u64(
        env_u64("AUTOVSOC_LDC_MAX_STRIDE", c.ldc_max_stride), 1,
        kHardMaxStride));
    c.ldc_max_frame_bytes = clamp_u64(
        env_u64("AUTOVSOC_LDC_MAX_FRAME_BYTES", c.ldc_max_frame_bytes), 1,
        kHardMaxFrameBytes);
    c.sip_max_buf = static_cast<uint32_t>(clamp_u64(
        env_u64("AUTOVSOC_SIP_MAX_BUF", c.sip_max_buf), 1, kHardMaxSipBuf));
    return c;
}

} // namespace autovsoc
