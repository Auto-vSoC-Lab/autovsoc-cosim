#include "infrastructure/soc_config.h"

#include <cstdlib>
#include <cstring>

namespace autovsoc {

namespace {

uint32_t env_u32(const char *name, uint32_t def)
{
    const char *v = std::getenv(name);
    if (!v || !*v) {
        return def;
    }
    char *end = nullptr;
    unsigned long long x = std::strtoull(v, &end, 0);
    if (end == v) {
        return def;
    }
    return static_cast<uint32_t>(x);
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
    const char *trace = std::getenv("AUTOVSOC_TRACE");
    c.trace_enabled = trace && *trace;

    c.dma_chunk = env_u32("AUTOVSOC_DMA_CHUNK", c.dma_chunk);
    c.isp_max_dim = env_u32("AUTOVSOC_ISP_MAX_DIM", c.isp_max_dim);
    c.isp_max_stride = env_u32("AUTOVSOC_ISP_MAX_STRIDE", c.isp_max_stride);
    c.ldc_max_dim = env_u32("AUTOVSOC_LDC_MAX_DIM", c.ldc_max_dim);
    c.ldc_max_stride = env_u32("AUTOVSOC_LDC_MAX_STRIDE", c.ldc_max_stride);
    c.ldc_max_frame_bytes =
        env_u32("AUTOVSOC_LDC_MAX_FRAME_BYTES",
                static_cast<uint32_t>(c.ldc_max_frame_bytes));
    c.sip_max_buf = env_u32("AUTOVSOC_SIP_MAX_BUF", c.sip_max_buf);
    return c;
}

} // namespace autovsoc
