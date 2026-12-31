#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace autovsoc {

// Bilinear sampler with edge clamping, exact baseline semantics.
class LdcInterpolationEngine {
public:
    static void sample(const uint8_t *src, int sw, int sh, int stride,
                       double sx, double sy, uint8_t out[3])
    {
        if (sx < 0) {
            sx = 0;
        }
        if (sy < 0) {
            sy = 0;
        }
        if (sx > sw - 1) {
            sx = sw - 1;
        }
        if (sy > sh - 1) {
            sy = sh - 1;
        }
        int x0 = static_cast<int>(std::floor(sx));
        int y0 = static_cast<int>(std::floor(sy));
        if (x0 > sw - 1) {
            x0 = sw - 1;
        }
        if (y0 > sh - 1) {
            y0 = sh - 1;
        }
        const int x1 = std::min(x0 + 1, sw - 1);
        const int y1 = std::min(y0 + 1, sh - 1);
        const double wx = sx - x0;
        const double wy = sy - y0;
        for (int c = 0; c < 3; c++) {
            const double v00 = src[y0 * stride + x0 * 3 + c];
            const double v10 = src[y0 * stride + x1 * 3 + c];
            const double v01 = src[y1 * stride + x0 * 3 + c];
            const double v11 = src[y1 * stride + x1 * 3 + c];
            const double v = v00 * (1 - wx) * (1 - wy) +
                             v10 * wx * (1 - wy) +
                             v01 * (1 - wx) * wy + v11 * wx * wy;
            const int iv = static_cast<int>(std::lround(v));
            out[c] = static_cast<uint8_t>(std::max(0, std::min(255, iv)));
        }
    }
};

} // namespace autovsoc
