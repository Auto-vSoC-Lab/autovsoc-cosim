#include <systemc>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "ips/npu/npu_engine.h"
#include "ips/npu/npu_ip.h"
#include "interconnect/dma_fabric.h"
#include "memory/memory_service.h"
#include "memory/sparse_memory.h"

using namespace autovsoc;

static int failures = 0;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__,     \
                         #cond);                                             \
            failures++;                                                      \
        }                                                                    \
    } while (0)

static bool make_system(SocAddressMap &map, MemoryService &mem,
                        SparseMemory &target, DmaFabric *&fabric_out)
{
    std::string err;
    AddressRegion dram;
    dram.id = "dram";
    dram.name = "DRAM";
    dram.base = 0x80000000ull;
    dram.size = 0x10000ull;
    dram.kind = RegionKind::Ram;
    dram.owner = "qemu";
    dram.cpu_access = "rw";
    dram.dma_access = "rw";
    dram.backend = "qemu_ram";
    dram.security_policy = "none";
    dram.reset_policy = "ddr";
    dram.mapping_owner = "qemu_machine";
    if (!map.add_region(dram, &err)) return false;
    mem.set_address_map(&map);
    if (!mem.attach_target("dram", &target, &err)) return false;
    fabric_out = new DmaFabric(map, mem);
    return true;
}

static void write_mem(SparseMemory &mem, uint64_t addr,
                      const std::vector<uint8_t> &data)
{
    MemoryRequest r;
    r.address = addr;
    r.data = const_cast<uint8_t *>(data.data());
    r.length = data.size();
    r.attributes.initiator = MemoryInitiator::Dma;
    r.access = MemoryAccessType::Write;
    CHECK(mem.write(r).ok());
}

static std::vector<uint8_t> read_mem(SparseMemory &mem, uint64_t addr,
                                     size_t len)
{
    std::vector<uint8_t> out(len);
    MemoryRequest r;
    r.address = addr;
    r.data = out.data();
    r.length = len;
    r.attributes.initiator = MemoryInitiator::Dma;
    r.access = MemoryAccessType::Read;
    CHECK(mem.read(r).ok());
    return out;
}

static void test_engine()
{
    std::string err;
    NpuParams p;
    // Copy INT8 & INT16.
    const uint8_t src8[] = { 1, 2, 3, 4 };
    uint8_t dst[8] = {};
    p.count = 4;
    CHECK(NpuEngine::execute(static_cast<uint32_t>(NpuOp::Copy),
                             NpuDtype::Int8, p, src8, sizeof src8,
                             nullptr, 0, nullptr, 0, dst, 4, &err));
    CHECK(std::memcmp(src8, dst, 4) == 0);
    // ReLU INT8.
    const uint8_t relu_in[4] = { 0xf6, 0x03, 0x80, 0x7f };
    CHECK(NpuEngine::execute(static_cast<uint32_t>(NpuOp::Relu),
                             NpuDtype::Int8, p, relu_in, 4, nullptr, 0,
                             nullptr, 0, dst, 4, &err));
    CHECK(dst[0] == 0 && dst[1] == 3 && dst[2] == 0 && dst[3] == 127);
    // Add INT8.
    const uint8_t add_in[4] = { 1, 2, 3, 4 };
    const uint8_t add_w[4] = { 10, 20, 30, 40 };
    CHECK(NpuEngine::execute(static_cast<uint32_t>(NpuOp::Add),
                             NpuDtype::Int8, p, add_in, 4, add_w, 4,
                             nullptr, 0, dst, 4, &err));
    CHECK(dst[0] == 11 && dst[1] == 22 && dst[2] == 33 && dst[3] == 44);

    // MatMul 2x2 INT8 -> [19,22;43,50].
    NpuParams mm;
    mm.m = 2; mm.n = 2; mm.k = 2;
    const uint8_t a[4] = { 1, 2, 3, 4 };
    const uint8_t b[4] = { 5, 6, 7, 8 };
    uint8_t out[4] = {};
    CHECK(NpuEngine::execute(static_cast<uint32_t>(NpuOp::MatMul),
                             NpuDtype::Int8, mm, a, 4, b, 4, nullptr, 0,
                             out, 4, &err));
    CHECK(out[0] == 19 && out[1] == 22 && out[2] == 43 && out[3] == 50);
    // MatMul INT16.
    std::vector<uint8_t> a16(8), b16(8), o16(8);
    int16_t av[4] = { 1, 2, 3, 4 }, bv[4] = { 5, 6, 7, 8 };
    std::memcpy(a16.data(), av, 8);
    std::memcpy(b16.data(), bv, 8);
    CHECK(NpuEngine::execute(static_cast<uint32_t>(NpuOp::MatMul),
                             NpuDtype::Int16, mm, a16.data(), 8, b16.data(),
                             8, nullptr, 0, o16.data(), 8, &err));
    int16_t ov[4] = {};
    std::memcpy(ov, o16.data(), 8);
    CHECK(ov[0] == 19 && ov[1] == 22 && ov[2] == 43 && ov[3] == 50);

    // Conv2d 3x3x1 identity center kernel.
    NpuParams cv;
    cv.h = 3; cv.w = 3; cv.c = 1; cv.oc = 1; cv.stride = 1; cv.pad = 1;
    const uint8_t input[9] = { 1, 2, 3, 4, 5, 6, 7, 8, 9 };
    uint8_t kernel[9] = {};
    kernel[4] = 1;
    uint8_t cout[9] = {};
    CHECK(NpuEngine::execute(static_cast<uint32_t>(NpuOp::Conv2d),
                             NpuDtype::Int8, cv, input, 9, kernel, 9,
                             nullptr, 0, cout, 9, &err));
    CHECK(std::memcmp(input, cout, 9) == 0);
    // Depthwise 2 channels identity center kernel.
    NpuParams dw;
    dw.h = 2; dw.w = 2; dw.c = 2; dw.stride = 1; dw.pad = 1;
    const uint8_t din[8] = { 1, 10, 2, 20, 3, 30, 4, 40 };
    uint8_t dk[18] = {};
    dk[4] = 1;  // channel 0 center (index ch*9 + 4)
    dk[13] = 1; // channel 1 center
    uint8_t dout[8] = {};
    CHECK(NpuEngine::execute(static_cast<uint32_t>(NpuOp::DepthwiseConv2d),
                             NpuDtype::Int8, dw, din, 8, dk, 18,
                             nullptr, 0, dout, 8, &err));
    CHECK(std::memcmp(din, dout, 8) == 0);
    // MaxPool 2x2.
    NpuParams mp;
    mp.h = 2; mp.w = 2; mp.c = 1;
    const uint8_t pin[4] = { 1, 9, 4, 3 };
    uint8_t pout[1] = {};
    CHECK(NpuEngine::execute(static_cast<uint32_t>(NpuOp::MaxPool2x2),
                             NpuDtype::Int8, mp, pin, 4, nullptr, 0,
                             nullptr, 0, pout, 1, &err));
    CHECK(pout[0] == 9);

    // Explicit unsupported op / bad shape.
    CHECK(!NpuEngine::execute(99, NpuDtype::Int8, p, src8, 4, nullptr, 0,
                              nullptr, 0, dst, 4, &err));
    CHECK(err == "UNSUPPORTED_OP");
    NpuParams bad;
    bad.h = 3; bad.w = 3; bad.c = 1; bad.oc = 1; bad.stride = 2; bad.pad = 1;
    size_t sl, wl, xl, dl;
    CHECK(!NpuEngine::plan(static_cast<uint32_t>(NpuOp::Conv2d),
                           NpuDtype::Int8, bad, sl, wl, xl, dl, &err));
    CHECK(err == "BAD_SHAPE");
}

static void test_npu_ip()
{
    SocAddressMap map;
    SparseMemory target(0x80000000ull, 0x10000ull);
    MemoryService mem(&map);
    DmaFabric *fabric = nullptr;
    CHECK(make_system(map, mem, target, fabric));
    CHECK(fabric != nullptr);
    if (!fabric) return;
    auto release = [&]() { delete fabric; };

    // Register-style INT8 MatMul with descriptor fields LOW/HIGH.
    target.reset();
    std::vector<uint8_t> a = { 1, 2, 3, 4 };
    std::vector<uint8_t> b = { 5, 6, 7, 8 };
    write_mem(target, 0x80000000ull, a);
    write_mem(target, 0x80000010ull, b);
    NpuIp npu(fabric);
    uint32_t irqs = 0;
    npu.on_irq_change = [&]() { irqs++; };
    CHECK(npu.read_reg(0x00) == NpuIp::kVersion);
    npu.write_reg(0x40, static_cast<uint32_t>(NpuOp::MatMul));
    npu.write_reg(0x44, 0);
    npu.write_reg(0x48, 0x80000000u);
    npu.write_reg(0x4c, 0);
    npu.write_reg(0x50, 0x80000100u);
    npu.write_reg(0x54, 0);
    npu.write_reg(0x58, 0x80000010u);
    npu.write_reg(0x5c, 0);
    size_t src_sz = 0, w_sz = 0, x_sz = 0, out_sz = 0;
    std::string err;
    NpuParams mp;
    mp.m = 2; mp.n = 2; mp.k = 2;
    CHECK(NpuEngine::plan(static_cast<uint32_t>(NpuOp::MatMul),
                          NpuDtype::Int8, mp, src_sz, w_sz, x_sz, out_sz,
                          &err));
    CHECK(src_sz == 4 && w_sz == 4 && out_sz == 4);
    npu.write_reg(0x68, 2);
    npu.write_reg(0x6c, 2);
    npu.write_reg(0x70, 2);
    npu.write_reg(0x90, 0x020);
    npu.write_reg(0x0c, 3);
    npu.write_reg(0x04, 1 | 2);
    CHECK((npu.read_reg(0x08) & 2u) != 0);
    CHECK((npu.read_reg(0x10) & 1u) != 0);
    CHECK(npu.irq());
    CHECK(npu.error_code() == NpuIp::ErrorCode::None);
    CHECK(npu.bytes_read() == 8 && npu.bytes_written() == 4);
    CHECK(npu.ops_count() == 1 && npu.commands_done() == 1);
    std::vector<uint8_t> got = read_mem(target, 0x80000100ull, 4);
    CHECK(got[0] == 19 && got[1] == 22 && got[2] == 43 && got[3] == 50);
    npu.write_reg(0x14, 3);
    CHECK(!npu.irq() && npu.error_code() == NpuIp::ErrorCode::None);
    (void)irqs;

    // API submit/run for Conv2d via fabric.
    std::vector<uint8_t> input = { 1, 2, 3, 4, 5, 6, 7, 8, 9 };
    std::vector<uint8_t> kernel(9, 0);
    kernel[4] = 1;
    write_mem(target, 0x80000200ull, input);
    write_mem(target, 0x80000220ull, kernel);
    NpuCommand cmd;
    cmd.opcode = static_cast<uint32_t>(NpuOp::Conv2d);
    cmd.dtype = 0;
    cmd.src_addr = 0x80000200ull;
    cmd.weights_addr = 0x80000220ull;
    cmd.dest_addr = 0x80000300ull;
    cmd.h = 3; cmd.w = 3; cmd.c = 1; cmd.oc = 1; cmd.stride = 1; cmd.pad = 1;
    cmd.stream_id = 0x020;
    CHECK(npu.submit(cmd, &err));
    CHECK(npu.run_all(&err));
    got = read_mem(target, 0x80000300ull, 9);
    CHECK(std::memcmp(got.data(), input.data(), 9) == 0);

    // Queue full explicit.
    NpuIp qip(fabric, 1u << 20, 2);
    NpuCommand copy;
    copy.opcode = static_cast<uint32_t>(NpuOp::Copy);
    copy.dtype = 0;
    copy.src_addr = 0x80000000ull;
    copy.dest_addr = 0x80000100ull;
    copy.count = 4;
    qip.write_reg(0x48, 0x80000000u);
    CHECK(qip.submit(copy, &err));
    CHECK(qip.submit(copy, &err));
    CHECK(!qip.submit(copy, &err) && err == "QUEUE_FULL");
    CHECK(qip.error_code() == NpuIp::ErrorCode::QueueFull);
    CHECK((qip.read_reg(0x08) & 8u) != 0);
    qip.reset();
    CHECK(qip.queue_pending() == 0 && qip.error_code() == NpuIp::ErrorCode::None);

    // Descriptor/shape/SRAM errors and DMA fault.
    NpuCommand bad = copy;
    bad.opcode = 99;
    CHECK(!qip.submit(bad, &err));
    CHECK(qip.error_code() == NpuIp::ErrorCode::BadOpcode);
    qip.reset();
    bad = copy;
    bad.dtype = 9;
    CHECK(!qip.submit(bad, &err));
    CHECK(qip.error_code() == NpuIp::ErrorCode::BadDtype);
    qip.reset();
    bad = copy;
    bad.count = (1u << 20) + 1; // > local SRAM
    CHECK(!qip.submit(bad, &err));
    CHECK(qip.error_code() == NpuIp::ErrorCode::SramOverflow);
    qip.reset();
    bad = copy;
    bad.src_addr = 0x70000000ull; // unmapped
    CHECK(qip.submit(bad, &err));
    CHECK(!qip.step(&err));
    CHECK(qip.error_code() == NpuIp::ErrorCode::DmaError);
    CHECK((qip.read_reg(0x10) & 2u) != 0);

    // Reset cancellation of queued commands; disabled explicit error.
    qip.reset();
    CHECK(qip.submit(copy, &err));
    CHECK(qip.submit(copy, &err));
    qip.reset();
    CHECK(qip.queue_pending() == 0 && !qip.done() && !qip.irq());
    qip.set_enabled(false);
    CHECK(!qip.submit(copy, &err) && err == "DISABLED");
    CHECK(qip.error_code() == NpuIp::ErrorCode::Disabled);
    qip.set_enabled(true);
    CHECK(qip.submit(copy, &err) && qip.run_all(&err));
    CHECK(qip.read_reg(0x08) & 2u);

    // Direct SRAM bounds.
    NpuSram sram(64);
    uint8_t buf[8] = {};
    CHECK(sram.write(0, buf, 8));
    CHECK(!sram.write(60, buf, 8));
    CHECK(!sram.read(60, buf, 8));

    release();
}

int sc_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    test_engine();
    test_npu_ip();
    if (failures) {
        std::fprintf(stderr, "NPU TESTS FAILED: %d\n", failures);
        return 1;
    }
    std::printf("ALL NPU TESTS PASSED\n");
    return 0;
}
