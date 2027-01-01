#include "ips/npu/npu_engine.h"

#include <algorithm>
#include <cstring>
#include <vector>

namespace autovsoc {

size_t NpuEngine::elem_size(NpuDtype dtype)
{
    return dtype == NpuDtype::Int16 ? 2u : 1u;
}

bool NpuEngine::supported_op(uint32_t opcode)
{
    return opcode <= static_cast<uint32_t>(NpuOp::Add);
}

bool NpuEngine::supported_dtype(uint32_t dtype)
{
    return dtype <= static_cast<uint32_t>(NpuDtype::Int16);
}

bool NpuEngine::op_name(uint32_t opcode)
{
    return opcode <= static_cast<uint32_t>(NpuOp::Add);
}

static int32_t read_elem(const uint8_t *p, NpuDtype dt, size_t idx)
{
    if (dt == NpuDtype::Int16) {
        const uint16_t u = static_cast<uint16_t>(p[idx * 2]) |
                           (static_cast<uint16_t>(p[idx * 2 + 1]) << 8);
        return static_cast<int32_t>(static_cast<int16_t>(u));
    }
    return static_cast<int32_t>(static_cast<int8_t>(p[idx]));
}

static void write_elem(uint8_t *p, NpuDtype dt, size_t idx, int32_t v)
{
    if (dt == NpuDtype::Int16) {
        v = std::max(-32768, std::min(32767, v));
        const uint16_t u = static_cast<uint16_t>(static_cast<int16_t>(v));
        p[idx * 2] = static_cast<uint8_t>(u & 0xffu);
        p[idx * 2 + 1] = static_cast<uint8_t>((u >> 8) & 0xffu);
    } else {
        v = std::max(-128, std::min(127, v));
        p[idx] = static_cast<uint8_t>(static_cast<int8_t>(v));
    }
}

bool NpuEngine::plan(uint32_t opcode, NpuDtype dtype, const NpuParams &p,
                     size_t &src_bytes, size_t &weights_bytes,
                     size_t &aux_bytes, size_t &out_bytes, std::string *err)
{
    src_bytes = weights_bytes = aux_bytes = out_bytes = 0;
    if (!supported_op(opcode)) {
        if (err) *err = "UNSUPPORTED_OP";
        return false;
    }
    const size_t es = elem_size(dtype);
    auto checked = [&](uint64_t elems, size_t &out) {
        if (elems > (1ull << 28) / es) {
            if (err) *err = "TENSOR_TOO_LARGE";
            return false;
        }
        out = static_cast<size_t>(elems) * es;
        return true;
    };
    switch (static_cast<NpuOp>(opcode)) {
    case NpuOp::Copy:
    case NpuOp::Relu:
        if (p.count == 0) {
            if (err) *err = "BAD_SHAPE";
            return false;
        }
        if (!checked(p.count, src_bytes) || !checked(p.count, out_bytes)) {
            return false;
        }
        return true;
    case NpuOp::Add:
        if (p.count == 0) {
            if (err) *err = "BAD_SHAPE";
            return false;
        }
        if (!checked(p.count, src_bytes) || !checked(p.count, weights_bytes) ||
            !checked(p.count, out_bytes)) {
            return false;
        }
        return true;
    case NpuOp::MatMul:
        if (p.m == 0 || p.n == 0 || p.k == 0) {
            if (err) *err = "BAD_SHAPE";
            return false;
        }
        if (!checked((uint64_t)p.m * p.k, src_bytes) ||
            !checked((uint64_t)p.k * p.n, weights_bytes) ||
            !checked((uint64_t)p.m * p.n, out_bytes)) {
            return false;
        }
        return true;
    case NpuOp::Conv2d:
        if (p.h == 0 || p.w == 0 || p.c == 0 || p.oc == 0 ||
            p.stride != 1 || p.pad != 1) {
            if (err) *err = "BAD_SHAPE";
            return false;
        }
        if (!checked((uint64_t)p.h * p.w * p.c, src_bytes) ||
            !checked((uint64_t)p.oc * p.c * 9, weights_bytes) ||
            !checked((uint64_t)p.h * p.w * p.oc, out_bytes)) {
            return false;
        }
        return true;
    case NpuOp::DepthwiseConv2d:
        if (p.h == 0 || p.w == 0 || p.c == 0 || p.stride != 1 || p.pad != 1) {
            if (err) *err = "BAD_SHAPE";
            return false;
        }
        if (!checked((uint64_t)p.h * p.w * p.c, src_bytes) ||
            !checked((uint64_t)p.c * 9, weights_bytes) ||
            !checked((uint64_t)p.h * p.w * p.c, out_bytes)) {
            return false;
        }
        return true;
    case NpuOp::MaxPool2x2:
        if (p.h == 0 || p.w == 0 || p.c == 0 || (p.h & 1u) || (p.w & 1u)) {
            if (err) *err = "BAD_SHAPE";
            return false;
        }
        if (!checked((uint64_t)p.h * p.w * p.c, src_bytes) ||
            !checked((uint64_t)(p.h / 2) * (p.w / 2) * p.c, out_bytes)) {
            return false;
        }
        return true;
    }
    if (err) *err = "UNSUPPORTED_OP";
    return false;
}

bool NpuEngine::execute(uint32_t opcode, NpuDtype dtype, const NpuParams &p,
                        const uint8_t *src, size_t src_len,
                        const uint8_t *weights, size_t weights_len,
                        const uint8_t *aux, size_t aux_len, uint8_t *dst,
                        size_t dst_len, std::string *err)
{
    (void)aux;
    (void)aux_len;
    size_t sl = 0, wl = 0, xl = 0, dl = 0;
    if (!plan(opcode, dtype, p, sl, wl, xl, dl, err)) {
        return false;
    }
    if (!src || !dst || src_len < sl || weights_len < wl || dst_len < dl) {
        if (err) *err = "BAD_BUFFER";
        return false;
    }
    switch (static_cast<NpuOp>(opcode)) {
    case NpuOp::Copy:
        std::memcpy(dst, src, dl);
        return true;
    case NpuOp::Relu:
        for (size_t i = 0; i < p.count; ++i) {
            const int32_t v = read_elem(src, dtype, i);
            write_elem(dst, dtype, i, std::max<int32_t>(0, v));
        }
        return true;
    case NpuOp::Add:
        if (!weights) {
            if (err) *err = "BAD_BUFFER";
            return false;
        }
        for (size_t i = 0; i < p.count; ++i) {
            write_elem(dst, dtype, i,
                       read_elem(src, dtype, i) + read_elem(weights, dtype, i));
        }
        return true;
    case NpuOp::MatMul:
        if (!weights) {
            if (err) *err = "BAD_BUFFER";
            return false;
        }
        for (uint32_t i = 0; i < p.m; ++i) {
            for (uint32_t j = 0; j < p.n; ++j) {
                int32_t acc = 0;
                for (uint32_t k = 0; k < p.k; ++k) {
                    acc += read_elem(src, dtype, (size_t)i * p.k + k) *
                           read_elem(weights, dtype, (size_t)k * p.n + j);
                }
                write_elem(dst, dtype, (size_t)i * p.n + j, acc);
            }
        }
        return true;
    case NpuOp::Conv2d:
        if (!weights) {
            if (err) *err = "BAD_BUFFER";
            return false;
        }
        for (uint32_t oy = 0; oy < p.h; ++oy) {
            for (uint32_t ox = 0; ox < p.w; ++ox) {
                for (uint32_t oc = 0; oc < p.oc; ++oc) {
                    int32_t acc = 0;
                    for (uint32_t ky = 0; ky < 3; ++ky) {
                        for (uint32_t kx = 0; kx < 3; ++kx) {
                            const int32_t iy = static_cast<int32_t>(oy) + (int32_t)ky - (int32_t)p.pad;
                            const int32_t ix = static_cast<int32_t>(ox) + (int32_t)kx - (int32_t)p.pad;
                            if (iy < 0 || ix < 0 || iy >= (int32_t)p.h ||
                                ix >= (int32_t)p.w) {
                                continue;
                            }
                            for (uint32_t ic = 0; ic < p.c; ++ic) {
                                const size_t si =
                                    ((size_t)iy * p.w + ix) * p.c + ic;
                                const size_t wi =
                                    (((size_t)oc * p.c + ic) * 3 + ky) * 3 + kx;
                                acc += read_elem(src, dtype, si) *
                                       read_elem(weights, dtype, wi);
                            }
                        }
                    }
                    write_elem(dst, dtype, ((size_t)oy * p.w + ox) * p.oc + oc, acc);
                }
            }
        }
        return true;
    case NpuOp::DepthwiseConv2d:
        if (!weights) {
            if (err) *err = "BAD_BUFFER";
            return false;
        }
        for (uint32_t oy = 0; oy < p.h; ++oy) {
            for (uint32_t ox = 0; ox < p.w; ++ox) {
                for (uint32_t ch = 0; ch < p.c; ++ch) {
                    int32_t acc = 0;
                    for (uint32_t ky = 0; ky < 3; ++ky) {
                        for (uint32_t kx = 0; kx < 3; ++kx) {
                            const int32_t iy = (int32_t)oy + (int32_t)ky - (int32_t)p.pad;
                            const int32_t ix = (int32_t)ox + (int32_t)kx - (int32_t)p.pad;
                            if (iy < 0 || ix < 0 || iy >= (int32_t)p.h ||
                                ix >= (int32_t)p.w) {
                                continue;
                            }
                            const size_t si =
                                ((size_t)iy * p.w + ix) * p.c + ch;
                            const size_t wi = (size_t)ch * 9 + ky * 3 + kx;
                            acc += read_elem(src, dtype, si) *
                                   read_elem(weights, dtype, wi);
                        }
                    }
                    write_elem(dst, dtype, ((size_t)oy * p.w + ox) * p.c + ch, acc);
                }
            }
        }
        return true;
    case NpuOp::MaxPool2x2: {
        const uint32_t oh = p.h / 2, ow = p.w / 2;
        for (uint32_t oy = 0; oy < oh; ++oy) {
            for (uint32_t ox = 0; ox < ow; ++ox) {
                for (uint32_t ch = 0; ch < p.c; ++ch) {
                    int32_t best = read_elem(
                        src, dtype, ((size_t)(oy * 2) * p.w + ox * 2) * p.c + ch);
                    for (uint32_t dy = 0; dy < 2; ++dy) {
                        for (uint32_t dx = 0; dx < 2; ++dx) {
                            const size_t si =
                                ((size_t)(oy * 2 + dy) * p.w + ox * 2 + dx) * p.c + ch;
                            best = std::max(best, read_elem(src, dtype, si));
                        }
                    }
                    write_elem(dst, dtype, ((size_t)oy * ow + ox) * p.c + ch, best);
                }
            }
        }
        return true;
    }
    }
    if (err) *err = "UNSUPPORTED_OP";
    return false;
}

} // namespace autovsoc
