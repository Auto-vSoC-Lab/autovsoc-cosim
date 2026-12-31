#pragma once

#include <cstdint>

namespace autovsoc {

// Pure coordinate generator; exact math preserved from the baseline LdcModule.
class LdcCoordinateGenerator {
public:
    static void compute(uint32_t dx, uint32_t dy, uint32_t src_w,
                        uint32_t src_h, uint32_t dest_w, uint32_t dest_h,
                        uint32_t mode, int32_t k1_raw, int32_t k2_raw,
                        double *sx, double *sy)
    {
        const double k1 = static_cast<double>(k1_raw) / 65536.0;
        const double k2 = static_cast<double>(k2_raw) / 65536.0;
        const double cxs = src_w / 2.0;
        const double cys = src_h / 2.0;
        const double cxd = dest_w / 2.0;
        const double cyd = dest_h / 2.0;
        const double nx = (dx + 0.5 - cxd) / cxd;
        const double ny = (dy + 0.5 - cyd) / cyd;
        double scale = 1.0;

        if (mode == 1) {
            const double r2 = nx * nx + ny * ny;
            scale = 1.0 + k1 * r2 + k2 * r2 * r2;
        }
        *sx = nx * scale * cxs + cxs - 0.5;
        *sy = ny * scale * cys + cys - 0.5;
    }
};

} // namespace autovsoc
