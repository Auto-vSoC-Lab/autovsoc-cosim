#include <systemc>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include "common/secure_mem.h"
#include "ips/ldc/ldc_ip.h"
#include "common/trace.h"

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

#define CHECK_EQ(actual, expected)                                           \
    do {                                                                     \
        unsigned long long _a = (unsigned long long)(actual);                \
        unsigned long long _e = (unsigned long long)(expected);              \
        if (_a != _e) {                                                      \
            std::fprintf(stderr, "FAIL %s:%d: %s = 0x%llx, expected 0x%llx\n", \
                         __FILE__, __LINE__, #actual, _a, _e);               \
            failures++;                                                      \
        }                                                                    \
    } while (0)

#define CHECK_NEAR(a, b, eps)                                                \
    do {                                                                     \
        double _a = (a);                                                     \
        double _b = (b);                                                     \
        if (std::fabs(_a - _b) > (eps)) {                                    \
            std::fprintf(stderr, "FAIL %s:%d: %s = %.12f, expected %.12f\n",  \
                         __FILE__, __LINE__, #a, _a, _b);                    \
            failures++;                                                      \
        }                                                                    \
    } while (0)

struct SelectFailMemory : SimpleMemory {
    uint32_t fail_read_lo = 0, fail_read_hi = 0;
    uint32_t fail_write_lo = 0, fail_write_hi = 0;
    bool read_fail_enabled = false;
    bool write_fail_enabled = false;

    SelectFailMemory(uint32_t base, size_t size) : SimpleMemory(base, size)
    {
    }

    bool read(uint32_t addr, void *buf, size_t len) override
    {
        if (read_fail_enabled && addr >= fail_read_lo &&
            addr < fail_read_hi) {
            return false;
        }
        return SimpleMemory::read(addr, buf, len);
    }

    bool write(uint32_t addr, const void *buf, size_t len) override
    {
        if (write_fail_enabled && addr >= fail_write_lo &&
            addr < fail_write_hi) {
            return false;
        }
        return SimpleMemory::write(addr, buf, len);
    }
};

static std::vector<uint8_t> load_file(const char *path)
{
    std::vector<uint8_t> out;
    FILE *f = std::fopen(path, "rb");
    if (!f) {
        return out;
    }
    std::fseek(f, 0, SEEK_END);
    long n = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (n > 0) {
        out.resize(static_cast<size_t>(n));
        size_t got = std::fread(out.data(), 1, out.size(), f);
        out.resize(got);
    }
    std::fclose(f);
    return out;
}

static void config_ldc(LdcModule &ldc, uint32_t src, uint32_t dst,
                       uint32_t sw, uint32_t sh, uint32_t dw, uint32_t dh,
                       uint32_t sstride, uint32_t dstride, uint32_t fmt,
                       uint32_t mode, int32_t k1 = 0, int32_t k2 = 0)
{
    ldc.write_reg(0x00, src);
    ldc.write_reg(0x04, dst);
    ldc.write_reg(0x08, sw);
    ldc.write_reg(0x0c, sh);
    ldc.write_reg(0x10, dw);
    ldc.write_reg(0x14, dh);
    ldc.write_reg(0x18, sstride);
    ldc.write_reg(0x1c, dstride);
    ldc.write_reg(0x20, fmt);
    ldc.write_reg(0x24, mode);
    ldc.write_reg(0x28, static_cast<uint32_t>(k1));
    ldc.write_reg(0x2c, static_cast<uint32_t>(k2));
}

static void test_identity_golden(LdcModule &ldc, SimpleMemory &mem)
{
    std::vector<uint8_t> src = load_file("tests/vectors/ldc_identity_src.bin");
    std::vector<uint8_t> dst = load_file("tests/vectors/ldc_identity_dst.bin");
    CHECK(src.size() == 192);
    CHECK(dst.size() == 192);
    if (src.size() != 192 || dst.size() != 192) {
        return;
    }
    CHECK(mem.write(0x80001000u, src.data(), src.size()));
    std::vector<uint8_t> pre(192, 0xee);
    CHECK(mem.write(0x80002000u, pre.data(), pre.size()));

    config_ldc(ldc, 0x80001000u, 0x80002000u, 8, 8, 8, 8, 24, 24, 0, 0);
    ldc.write_reg(0x30, 1);

    CHECK_EQ(ldc.read_reg(0x34), 1u);
    CHECK_EQ(ldc.read_reg(0x3c), 1u);
    std::vector<uint8_t> got(192);
    CHECK(mem.read(0x80002000u, got.data(), got.size()));
    CHECK(std::memcmp(got.data(), dst.data(), dst.size()) == 0);
}

static void test_radial_golden(LdcModule &ldc, SimpleMemory &mem)
{
    std::vector<uint8_t> src = load_file("tests/vectors/ldc_radial_src.bin");
    std::vector<uint8_t> dst = load_file("tests/vectors/ldc_radial_dst.bin");
    CHECK(src.size() == 192);
    CHECK(dst.size() == 192);
    if (src.size() != 192 || dst.size() != 192) {
        return;
    }
    CHECK(mem.write(0x80001000u, src.data(), src.size()));

    config_ldc(ldc, 0x80001000u, 0x80002000u, 8, 8, 8, 8, 24, 24, 0, 1,
               -8192, 0);
    ldc.write_reg(0x30, 1);
    CHECK_EQ(ldc.read_reg(0x34), 1u);

    std::vector<uint8_t> got(192);
    CHECK(mem.read(0x80002000u, got.data(), got.size()));
    CHECK(std::memcmp(got.data(), dst.data(), dst.size()) == 0);
}

static void test_nonzero_k2(LdcModule &ldc, SimpleMemory &mem)
{
    std::vector<uint8_t> src = load_file("tests/vectors/ldc_radial_src.bin");
    CHECK(src.size() == 192);
    if (src.size() != 192) {
        return;
    }
    CHECK(mem.write(0x80001000u, src.data(), src.size()));

    const int32_t k1 = -8192;
    const int32_t k2 = 4096;
    config_ldc(ldc, 0x80001000u, 0x80002000u, 8, 8, 8, 8, 24, 24, 0, 1,
               k1, k2);
    ldc.write_reg(0x30, 1);
    CHECK_EQ(ldc.read_reg(0x34), 1u);

    std::vector<uint8_t> expected(192, 0);
    for (uint32_t y = 0; y < 8; y++) {
        for (uint32_t x = 0; x < 8; x++) {
            double sx = 0, sy = 0;
            LdcCoordinateGenerator::compute(x, y, 8, 8, 8, 8, 1, k1, k2, &sx,
                                            &sy);
            LdcInterpolationEngine::sample(
                src.data(), 8, 8, 24, sx, sy,
                expected.data() + y * 24 + x * 3);
        }
    }
    std::vector<uint8_t> got(192);
    CHECK(mem.read(0x80002000u, got.data(), got.size()));
    CHECK(std::memcmp(got.data(), expected.data(), expected.size()) == 0);
}

static void test_stride_padding(LdcModule &ldc, SimpleMemory &mem)
{
    uint8_t src[4 * 16];
    std::memset(src, 0xaa, sizeof(src));
    for (int y = 0; y < 4; y++) {
        for (int x = 0; x < 12; x++) {
            src[y * 16 + x] = static_cast<uint8_t>(y * 16 + x + 1);
        }
    }
    CHECK(mem.write(0x80001000u, src, sizeof(src)));
    uint8_t pre[4 * 16];
    std::memset(pre, 0xee, sizeof(pre));
    CHECK(mem.write(0x80002000u, pre, sizeof(pre)));

    config_ldc(ldc, 0x80001000u, 0x80002000u, 4, 4, 4, 4, 16, 16, 0, 0);
    ldc.write_reg(0x30, 1);
    CHECK_EQ(ldc.read_reg(0x34), 1u);

    uint8_t got[4 * 16];
    CHECK(mem.read(0x80002000u, got, sizeof(got)));
    for (int y = 0; y < 4; y++) {
        CHECK(std::memcmp(got + y * 16, src + y * 16, 12) == 0);
        for (int i = 12; i < 16; i++) {
            CHECK_EQ(got[y * 16 + i], 0u);
        }
    }
}

static void test_interpolation_units()
{
    /* 2x2 distinct image, stride 6 (2*3) */
    uint8_t img[12] = {
        0, 10, 20,      100, 110, 120,
        200, 210, 220,  255, 255, 255,
    };
    uint8_t out[3] = {};
    LdcInterpolationEngine::sample(img, 2, 2, 6, 0.0, 0.0, out);
    CHECK_EQ(out[0], 0);
    CHECK_EQ(out[1], 10);
    CHECK_EQ(out[2], 20);

    LdcInterpolationEngine::sample(img, 2, 2, 6, 1.0, 1.0, out);
    CHECK_EQ(out[0], 255);
    CHECK_EQ(out[1], 255);
    CHECK_EQ(out[2], 255);

    LdcInterpolationEngine::sample(img, 2, 2, 6, 0.5, 0.5, out);
    CHECK_EQ(out[0], 139); /* 138.75 -> 139 */
    CHECK_EQ(out[1], 146); /* 146.25 -> 146 */
    CHECK_EQ(out[2], 154); /* 153.75 -> 154 */

    LdcInterpolationEngine::sample(img, 2, 2, 6, -5.0, -5.0, out);
    CHECK_EQ(out[0], 0);
    CHECK_EQ(out[1], 10);
    CHECK_EQ(out[2], 20);

    LdcInterpolationEngine::sample(img, 2, 2, 6, 10.0, 10.0, out);
    CHECK_EQ(out[0], 255);

    /* 3x3 image with distinct values and edge clamp at right/bottom. */
    uint8_t img3[3 * 9];
    for (int y = 0; y < 3; y++) {
        for (int x = 0; x < 3; x++) {
            int idx = y * 9 + x * 3;
            img3[idx] = static_cast<uint8_t>(y * 30 + x * 10 + 1);
            img3[idx + 1] = static_cast<uint8_t>(y * 30 + x * 10 + 2);
            img3[idx + 2] = static_cast<uint8_t>(y * 30 + x * 10 + 3);
        }
    }
    LdcInterpolationEngine::sample(img3, 3, 3, 9, 2.9, 2.9, out);
    CHECK_EQ(out[0], 81);
    CHECK_EQ(out[1], 82);
    CHECK_EQ(out[2], 83);
}

static void test_coordinate_units()
{
    double sx = 0, sy = 0;
    LdcCoordinateGenerator::compute(0, 0, 8, 8, 8, 8, 0, 0, 0, &sx, &sy);
    CHECK_NEAR(sx, 0.0, 1e-12);
    CHECK_NEAR(sy, 0.0, 1e-12);

    LdcCoordinateGenerator::compute(7, 7, 8, 8, 8, 8, 0, 0, 0, &sx, &sy);
    CHECK_NEAR(sx, 7.0, 1e-12);
    CHECK_NEAR(sy, 7.0, 1e-12);

    /* Q16.16: -8192 raw = -0.125 */
    LdcCoordinateGenerator::compute(0, 0, 8, 8, 8, 8, 1, -8192, 0, &sx, &sy);
    CHECK_NEAR(sx, 0.669921875, 1e-9);
    CHECK_NEAR(sy, 0.669921875, 1e-9);

    LdcCoordinateGenerator::compute(4, 4, 8, 8, 8, 8, 1, 0, 0, &sx, &sy);
    CHECK_NEAR(sx, 4.0, 1e-12);
    CHECK_NEAR(sy, 4.0, 1e-12);

    /* Mode 0 with different destination size: normalized resize; the
       corner maps outside the source and is edge-clamped by the sampler. */
    LdcCoordinateGenerator::compute(0, 0, 4, 4, 8, 8, 0, 0, 0, &sx, &sy);
    CHECK_NEAR(sx, -0.25, 1e-12);
    CHECK_NEAR(sy, -0.25, 1e-12);
}

static void test_invalid_configs(LdcModule &ldc)
{
    struct Case {
        uint32_t src, dst, sw, sh, dw, dh, ss, ds, fmt, mode;
    };
    const Case cases[] = {
        {0x80001000u, 0x80002000u, 2, 2, 2, 2, 6, 6, 0, 2},
        {0x80001000u, 0x80002000u, 2, 2, 2, 2, 6, 6, 1, 0},
        {0x80001000u, 0x80002000u, 0, 2, 2, 2, 6, 6, 0, 0},
        {0x80001000u, 0x80002000u, 257, 2, 2, 2, 771, 6, 0, 0},
        {0x80001000u, 0x80002000u, 2, 2, 2, 2, 5, 6, 0, 0},
        {0xffffffffu, 0x80002000u, 2, 2, 2, 2, 6, 6, 0, 0},
    };
    for (const Case &c : cases) {
        config_ldc(ldc, c.src, c.dst, c.sw, c.sh, c.dw, c.dh, c.ss, c.ds,
                   c.fmt, c.mode);
        ldc.write_reg(0x30, 1);
        CHECK_EQ(ldc.read_reg(0x34), 2u);
        CHECK_EQ(ldc.read_reg(0x3c) & 2u, 2u);
        CHECK(ldc.state() == IpJobState::Error);
    }

    ldc.reset();
    ldc.set_limits(256, 64, 1u << 20);
    config_ldc(ldc, 0x80001000u, 0x80002000u, 8, 8, 8, 8, 68, 68, 0, 0);
    ldc.write_reg(0x30, 1);
    CHECK_EQ(ldc.read_reg(0x34), 2u);

    ldc.reset();
    ldc.set_limits(256, 1024, 64);
    config_ldc(ldc, 0x80001000u, 0x80002000u, 8, 8, 8, 8, 24, 24, 0, 0);
    ldc.write_reg(0x30, 1);
    CHECK_EQ(ldc.read_reg(0x34), 2u);
    ldc.set_limits(256, 1024, 1u << 20);
}

static void test_dma_failures(LdcModule &ldc, SelectFailMemory &mem)
{
    uint8_t src[4 * 12] = {};
    CHECK(mem.write(0x80001000u, src, sizeof(src)));

    mem.read_fail_enabled = true;
    mem.fail_read_lo = 0x80001000u;
    mem.fail_read_hi = 0x80001100u;
    config_ldc(ldc, 0x80001000u, 0x80002000u, 4, 4, 4, 4, 12, 12, 0, 0);
    ldc.write_reg(0x30, 1);
    CHECK_EQ(ldc.read_reg(0x34), 2u);
    CHECK_EQ(ldc.read_reg(0x3c) & 2u, 2u);
    mem.read_fail_enabled = false;

    mem.write_fail_enabled = true;
    mem.fail_write_lo = 0x80002000u;
    mem.fail_write_hi = 0x80002100u;
    ldc.reset();
    config_ldc(ldc, 0x80001000u, 0x80002000u, 4, 4, 4, 4, 12, 12, 0, 0);
    ldc.write_reg(0x30, 1);
    CHECK_EQ(ldc.read_reg(0x34), 2u);
    mem.write_fail_enabled = false;
}

static void test_irq_semantics(LdcModule &ldc, SimpleMemory &mem)
{
    uint8_t src[12] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
    CHECK(mem.write(0x80001000u, src, sizeof(src)));

    ldc.reset();
    int cb_count = 0;
    ldc.on_irq_change = [&]() { cb_count++; };

    ldc.write_reg(0x38, 2);
    config_ldc(ldc, 0x80001000u, 0x80002000u, 2, 2, 2, 2, 5, 6, 0, 0);
    ldc.write_reg(0x30, 1);
    CHECK_EQ(ldc.read_reg(0x34), 2u);
    CHECK_EQ(ldc.read_reg(0x3c), 2u);
    CHECK(ldc.irq());
    CHECK(cb_count > 0);
    ldc.write_reg(0x40, 2);
    CHECK_EQ(ldc.read_reg(0x3c), 0u);
    CHECK(!ldc.irq());
    CHECK(ldc.state() == IpJobState::Idle);

    /* IRQ latch retention */
    config_ldc(ldc, 0x80001000u, 0x80002000u, 2, 2, 2, 2, 5, 6, 0, 0);
    ldc.write_reg(0x30, 1);
    CHECK_EQ(ldc.read_reg(0x3c), 2u);
    ldc.write_reg(0x38, 3);
    config_ldc(ldc, 0x80001000u, 0x80002000u, 2, 2, 2, 2, 6, 6, 0, 0);
    ldc.write_reg(0x30, 1);
    CHECK_EQ(ldc.read_reg(0x34), 1u);
    CHECK_EQ(ldc.read_reg(0x3c), 3u);
    ldc.write_reg(0x40, 3);
    CHECK_EQ(ldc.read_reg(0x3c), 0u);

    ldc.on_irq_change = nullptr;
}

static void test_timed_profile(LdcModule &timed, SimpleMemory &mem,
                               const TimingParams &tp)
{
    /* 4x4 RGB888 stride 12, identity mode */
    uint8_t src[48];
    for (size_t i = 0; i < sizeof(src); i++) {
        src[i] = static_cast<uint8_t>(i + 1);
    }
    CHECK(mem.write(0x80001000u, src, sizeof(src)));

    timed.reset();
    timed.set_profile(SimProfile::Timed);
    timed.set_timing(&tp);
    timed.set_limits(256, 1024, 1u << 20);
    timed.write_reg(0x38, 1);
    CHECK(!timed.irq());

    const uint64_t frame_bytes = 48;
    const double expected_ns =
        tp.setup_ns + tp.dma_fixed_ns + tp.dma_fixed_ns + tp.completion_ns;
    sc_core::sc_time expected(static_cast<double>(expected_ns),
                              sc_core::SC_NS);
    sc_core::sc_time t0 = sc_core::sc_time_stamp();
    sc_core::sc_time irq_time;
    bool irq_seen = false;
    bool output_present = false;
    timed.on_irq_change = [&]() {
        if (timed.irq() && !irq_seen) {
            irq_seen = true;
            irq_time = sc_core::sc_time_stamp();
            uint8_t got[48];
            if (mem.read(0x80002000u, got, sizeof(got))) {
                output_present =
                    std::memcmp(got, src, sizeof(got)) == 0;
            }
        }
    };

    config_ldc(timed, 0x80001000u, 0x80002000u, 4, 4, 4, 4, 12, 12, 0, 0);
    timed.write_reg(0x30, 1);
    CHECK(timed.state() == IpJobState::Busy);
    CHECK_EQ(timed.read_reg(0x34), 0u);
    CHECK(!timed.irq());

    /* START while BUSY rejected */
    timed.write_reg(0x30, 1);
    CHECK(timed.state() == IpJobState::Busy);

    sc_core::sc_start(1, sc_core::SC_US);
    CHECK(timed.state() == IpJobState::Done);
    CHECK_EQ(timed.read_reg(0x34), 1u);
    CHECK(timed.irq());
    CHECK(irq_seen);
    CHECK((irq_time - t0) == expected);
    CHECK(timed.last_job_time() == expected);
    CHECK(output_present);
    (void)frame_bytes;

    uint8_t got[48];
    CHECK(mem.read(0x80002000u, got, sizeof(got)));
    CHECK(std::memcmp(got, src, sizeof(got)) == 0);
    timed.on_irq_change = nullptr;
}

static void test_reset_during_job(LdcModule &timed, SimpleMemory &mem,
                                  const TimingParams &tp)
{
    timed.reset();
    timed.set_profile(SimProfile::Timed);
    timed.set_timing(&tp);
    uint8_t src[48];
    for (size_t i = 0; i < sizeof(src); i++) {
        src[i] = static_cast<uint8_t>(i + 3);
    }
    CHECK(mem.write(0x80001000u, src, sizeof(src)));
    uint8_t before[48];
    CHECK(mem.read(0x80002000u, before, sizeof(before)));

    config_ldc(timed, 0x80001000u, 0x80002000u, 4, 4, 4, 4, 12, 12, 0, 0);
    timed.write_reg(0x30, 1);
    CHECK(timed.state() == IpJobState::Busy);

    sc_core::sc_start(50, sc_core::SC_NS);
    timed.reset();
    sc_core::sc_start(1, sc_core::SC_US);

    CHECK(timed.state() == IpJobState::Idle);
    CHECK_EQ(timed.read_reg(0x34), 0u);
    CHECK_EQ(timed.read_reg(0x3c), 0u);
    CHECK(!timed.irq());
    uint8_t after[48];
    CHECK(mem.read(0x80002000u, after, sizeof(after)));
    CHECK(std::memcmp(before, after, sizeof(before)) == 0);
}

static void test_timed_commit_and_reset(LdcModule &timed, SimpleMemory &mem,
                                        const TimingParams &tp2)
{
    uint8_t src[48];
    for (size_t i = 0; i < sizeof(src); i++) {
        src[i] = static_cast<uint8_t>(i + 1);
    }
    CHECK(mem.write(0x80001000u, src, sizeof(src)));
    uint8_t sentinel[48];
    std::memset(sentinel, 0xa5, sizeof(sentinel));

    /* Case A: reset during processing wait -> no destination commit. */
    timed.reset();
    timed.set_profile(SimProfile::Timed);
    timed.set_timing(&tp2);
    CHECK(mem.write(0x80002000u, sentinel, sizeof(sentinel)));
    config_ldc(timed, 0x80001000u, 0x80002000u, 4, 4, 4, 4, 12, 12, 0, 0);
    timed.write_reg(0x30, 1);
    sc_core::sc_start(20, sc_core::SC_NS);
    uint8_t during[48];
    CHECK(mem.read(0x80002000u, during, sizeof(during)));
    CHECK(std::memcmp(during, sentinel, sizeof(sentinel)) == 0);
    timed.reset();
    sc_core::sc_start(1, sc_core::SC_US);
    CHECK(timed.state() == IpJobState::Idle);
    CHECK_EQ(timed.read_reg(0x34), 0u);
    CHECK_EQ(timed.read_reg(0x3c), 0u);
    CHECK(!timed.irq());
    uint8_t after[48];
    CHECK(mem.read(0x80002000u, after, sizeof(after)));
    CHECK(std::memcmp(after, sentinel, sizeof(sentinel)) == 0);

    /* Case B: reset during DMA-write latency -> no destination commit. */
    timed.reset();
    timed.set_profile(SimProfile::Timed);
    timed.set_timing(&tp2);
    CHECK(mem.write(0x80002000u, sentinel, sizeof(sentinel)));
    config_ldc(timed, 0x80001000u, 0x80002000u, 4, 4, 4, 4, 12, 12, 0, 0);
    timed.write_reg(0x30, 1);
    sc_core::sc_start(30, sc_core::SC_NS);
    timed.reset();
    sc_core::sc_start(1, sc_core::SC_US);
    CHECK(timed.state() == IpJobState::Idle);
    CHECK_EQ(timed.read_reg(0x34), 0u);
    CHECK_EQ(timed.read_reg(0x3c), 0u);
    CHECK(!timed.irq());
    CHECK(mem.read(0x80002000u, after, sizeof(after)));
    CHECK(std::memcmp(after, sentinel, sizeof(sentinel)) == 0);

    /* Case C: reset during completion wait after DMA commit -> output
       remains in guest memory (no rollback) but no DONE/IRQ is published. */
    timed.reset();
    timed.set_profile(SimProfile::Timed);
    timed.set_timing(&tp2);
    CHECK(mem.write(0x80002000u, sentinel, sizeof(sentinel)));
    config_ldc(timed, 0x80001000u, 0x80002000u, 4, 4, 4, 4, 12, 12, 0, 0);
    timed.write_reg(0x30, 1);
    sc_core::sc_start(40, sc_core::SC_NS);
    timed.reset();
    sc_core::sc_start(1, sc_core::SC_US);
    CHECK(timed.state() == IpJobState::Idle);
    CHECK_EQ(timed.read_reg(0x34), 0u);
    CHECK_EQ(timed.read_reg(0x3c), 0u);
    CHECK(!timed.irq());
    CHECK(mem.read(0x80002000u, after, sizeof(after)));
    CHECK(std::memcmp(after, src, sizeof(src)) == 0);
}

int sc_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    SimpleMemory mem(0x80000000u, 0x400000u);
    SelectFailMemory fail_mem(0x80000000u, 0x400000u);
    SimpleMemory timed_mem(0x80000000u, 0x400000u);

    TimingParams tp;
    tp.setup_ns = 100.0;
    tp.dma_fixed_ns = 10.0;
    tp.dma_bytes_per_sec = 0.0;
    tp.process_work_units_per_sec = 0.0;
    tp.completion_ns = 50.0;

    TimingParams tp2;
    tp2.setup_ns = 0.0;
    tp2.dma_fixed_ns = 10.0;
    tp2.dma_bytes_per_sec = 0.0;
    tp2.process_work_units_per_sec = 1e9;
    tp2.completion_ns = 10.0;

    LdcModule ldc("ldc", &mem);
    LdcModule fail_ldc("fail_ldc", &fail_mem);
    LdcModule timed("timed_ldc", &timed_mem, &tp);
    LdcModule no_mem("ldc_no_mem", nullptr);
    ldc.reset();
    fail_ldc.reset();
    timed.reset();
    timed.set_profile(SimProfile::Timed);
    timed.set_timing(&tp);
    no_mem.reset();

    sc_core::sc_start(sc_core::SC_ZERO_TIME);

    test_identity_golden(ldc, mem);
    test_radial_golden(ldc, mem);
    test_nonzero_k2(ldc, mem);
    test_stride_padding(ldc, mem);
    test_interpolation_units();
    test_coordinate_units();
    test_invalid_configs(ldc);
    test_dma_failures(fail_ldc, fail_mem);
    test_irq_semantics(ldc, mem);
    test_timed_profile(timed, timed_mem, tp);
    test_reset_during_job(timed, timed_mem, tp);
    test_timed_commit_and_reset(timed, timed_mem, tp2);

    /* missing memory */
    config_ldc(no_mem, 0x80001000u, 0x80002000u, 2, 2, 2, 2, 6, 6, 0, 0);
    no_mem.write_reg(0x30, 1);
    CHECK_EQ(no_mem.read_reg(0x34), 2u);

    if (failures == 0) {
        std::printf("ALL LDC TESTS PASSED\n");
        return 0;
    }
    std::fprintf(stderr, "%d test(s) FAILED\n", failures);
    return 1;
}
