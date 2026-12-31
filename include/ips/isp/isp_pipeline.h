#pragma once

#include <cstdint>
#include <memory>

#include "ips/isp/isp_stage.h"

namespace autovsoc {

class PassThroughStage : public IspStage {
public:
    StageResult process(const IspRowView &in, IspRowView &out,
                        const IspStageConfig &cfg) override;
};

class Rgb888ToArgb8888Stage : public IspStage {
public:
    StageResult process(const IspRowView &in, IspRowView &out,
                        const IspStageConfig &cfg) override;
};

class IspProcessingPipeline {
public:
    IspProcessingPipeline(uint32_t src_format, uint32_t dest_format);

    bool valid() const;
    StageResult run(const IspRowView &in, IspRowView &out, const IspStageConfig &cfg);

private:
    std::unique_ptr<IspStage> stage_;
    bool valid_ = false;
};

} // namespace autovsoc
