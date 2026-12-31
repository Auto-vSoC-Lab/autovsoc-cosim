#include "ips/isp/isp_pipeline.h"

#include <cstring>

namespace autovsoc {

StageResult PassThroughStage::process(const IspRowView &in, IspRowView &out,
                                      const IspStageConfig &cfg)
{
    (void)cfg;
    if (in.format != out.format) {
        return {false, 3};
    }
    const uint32_t bpp = in.format ? 4u : 3u;
    if (out.stride < out.width * bpp) {
        return {false, 4};
    }
    std::memcpy(out.data, in.data, static_cast<size_t>(in.width) * bpp);
    return {true, 0};
}

StageResult Rgb888ToArgb8888Stage::process(const IspRowView &in,
                                           IspRowView &out,
                                           const IspStageConfig &cfg)
{
    (void)cfg;
    if (in.format != 0 || out.format != 1) {
        return {false, 3};
    }
    if (out.stride < out.width * 4u) {
        return {false, 4};
    }
    for (uint32_t x = 0; x < in.width; x++) {
        out.data[x * 4 + 0] = in.data[x * 3 + 2];
        out.data[x * 4 + 1] = in.data[x * 3 + 1];
        out.data[x * 4 + 2] = in.data[x * 3 + 0];
        out.data[x * 4 + 3] = 0xff;
    }
    return {true, 0};
}

IspProcessingPipeline::IspProcessingPipeline(uint32_t src_format,
                                             uint32_t dest_format)
{
    if (src_format > 1 || dest_format > 1) {
        return;
    }
    if (src_format == dest_format) {
        stage_ = std::make_unique<PassThroughStage>();
        valid_ = true;
    } else if (src_format == 0 && dest_format == 1) {
        stage_ = std::make_unique<Rgb888ToArgb8888Stage>();
        valid_ = true;
    }
}

bool IspProcessingPipeline::valid() const
{
    return valid_ && stage_ != nullptr;
}

StageResult IspProcessingPipeline::run(const IspRowView &in, IspRowView &out,
                                       const IspStageConfig &cfg)
{
    if (!valid()) {
        return {false, 3};
    }
    return stage_->process(in, out, cfg);
}

} // namespace autovsoc
