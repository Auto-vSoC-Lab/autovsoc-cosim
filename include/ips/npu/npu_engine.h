#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace autovsoc {

enum class NpuOp : uint32_t {
    Copy = 0,
    MatMul = 1,
    Conv2d = 2,
    DepthwiseConv2d = 3,
    Relu = 4,
    MaxPool2x2 = 5,
    Add = 6,
};

enum class NpuDtype : uint32_t { Int8 = 0, Int16 = 1 };

struct NpuParams {
    uint32_t m = 0, n = 0, k = 0;
    uint32_t h = 0, w = 0, c = 0, oc = 0;
    uint32_t stride = 1, pad = 0;
    uint32_t count = 0;
};

class NpuEngine {
public:
    static size_t elem_size(NpuDtype dtype);
    static bool supported_op(uint32_t opcode);
    static bool supported_dtype(uint32_t dtype);
    static bool op_name(uint32_t opcode);

    static bool plan(uint32_t opcode, NpuDtype dtype, const NpuParams &p,
                     size_t &src_bytes, size_t &weights_bytes,
                     size_t &aux_bytes, size_t &out_bytes, std::string *err);
    static bool execute(uint32_t opcode, NpuDtype dtype, const NpuParams &p,
                        const uint8_t *src, size_t src_len,
                        const uint8_t *weights, size_t weights_len,
                        const uint8_t *aux, size_t aux_len,
                        uint8_t *dst, size_t dst_len, std::string *err);
};

} // namespace autovsoc
