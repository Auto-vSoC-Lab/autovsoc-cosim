#pragma once

#include <cstdint>

namespace autovsoc {

struct IspRowView {
    uint8_t *data;
    uint32_t width;
    uint32_t stride;
    uint32_t format;
};

struct StageResult {
    bool ok = true;
    uint32_t error = 0;
};

struct IspStageConfig {
    uint32_t src_format = 0;
    uint32_t dest_format = 0;
};

class IspStage {
public:
    virtual ~IspStage() = default;
    virtual StageResult process(const IspRowView &in, IspRowView &out,
                                const IspStageConfig &cfg) = 0;
};

} // namespace autovsoc
