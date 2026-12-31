#include <systemc>
#include <cstdio>
#include <cstring>
#include <vector>

#include "common/secure_mem.h"
#include "ips/isp/isp_ip.h"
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

static void config_isp(IspModule &isp, uint32_t src, uint32_t dst, uint32_t w,
                       uint32_t h, uint32_t src_stride, uint32_t dst_stride,
                       uint32_t src_fmt, uint32_t dst_fmt, uint32_t config = 1)
{
    isp.write_reg(0x00, src);
    isp.write_reg(0x04, dst);
    isp.write_reg(0x08, w);
    isp.write_reg(0x0c, h);
    isp.write_reg(0x10, src_stride);
    isp.write_reg(0x14, dst_stride);
    isp.write_reg(0x18, src_fmt);
    isp.write_reg(0x1c, dst_fmt);
    isp.write_reg(0x20, config);
}

static void test_passthrough_golden(IspModule &isp, SimpleMemory &mem)
{
    std::vector<uint8_t> src = load_file("tests/vectors/isp_passthrough_src.bin");
    std::vector<uint8_t> dst = load_file("tests/vectors/isp_passthrough_dst.bin");
    CHECK(src.size() == 32);
    CHECK(dst.size() == 32);
    if (src.size() != 32 || dst.size() != 32) {
        return;
    }
    CHECK(mem.write(0x80001000u, src.data(), src.size()));
    std::vector<uint8_t> pre(32, 0xee);
    CHECK(mem.write(0x80002000u, pre.data(), pre.size()));

    config_isp(isp, 0x80001000u, 0x80002000u, 4, 2, 16, 16, 0, 0);
    isp.write_reg(0x24, 1);

    CHECK_EQ(isp.read_reg(0x28), 1u);
    CHECK_EQ(isp.read_reg(0x30), 1u);
    std::vector<uint8_t> got(32);
    CHECK(mem.read(0x80002000u, got.data(), got.size()));
    CHECK(std::memcmp(got.data(), dst.data(), dst.size()) == 0);
    /* first/last visible pixel checks */
    CHECK_EQ(got[0], dst[0]);
    CHECK_EQ(got[23], dst[23]);
}

static void test_argb_passthrough(IspModule &isp, SimpleMemory &mem)
{
    uint8_t src[2 * 12];
    for (size_t i = 0; i < sizeof(src); i++) {
        src[i] = static_cast<uint8_t>(0x10 + i);
    }
    CHECK(mem.write(0x80001000u, src, sizeof(src)));
    uint8_t pre[2 * 12];
    std::memset(pre, 0xee, sizeof(pre));
    CHECK(mem.write(0x80002000u, pre, sizeof(pre)));

    config_isp(isp, 0x80001000u, 0x80002000u, 2, 2, 12, 12, 1, 1);
    isp.write_reg(0x24, 1);
    CHECK_EQ(isp.read_reg(0x28), 1u);

    uint8_t got[2 * 12];
    CHECK(mem.read(0x80002000u, got, sizeof(got)));
    for (int y = 0; y < 2; y++) {
        CHECK(std::memcmp(got + y * 12, src + y * 12, 8) == 0);
        for (int i = 8; i < 12; i++) {
            CHECK_EQ(got[y * 12 + i], 0u);
        }
    }
}

static void test_rgb2argb_golden(IspModule &isp, SimpleMemory &mem)
{
    std::vector<uint8_t> src = load_file("tests/vectors/isp_rgb2argb_src.bin");
    std::vector<uint8_t> dst = load_file("tests/vectors/isp_rgb2argb_dst.bin");
    CHECK(src.size() == 60);
    CHECK(dst.size() == 72);
    if (src.size() != 60 || dst.size() != 72) {
        return;
    }
    CHECK(mem.write(0x80001000u, src.data(), src.size()));
    std::vector<uint8_t> pre(72, 0xee);
    CHECK(mem.write(0x80002000u, pre.data(), pre.size()));

    config_isp(isp, 0x80001000u, 0x80002000u, 5, 3, 20, 24, 0, 1);
    isp.write_reg(0x24, 1);
    CHECK_EQ(isp.read_reg(0x28), 1u);
    CHECK_EQ(isp.read_reg(0x30), 1u);

    std::vector<uint8_t> got(72);
    CHECK(mem.read(0x80002000u, got.data(), got.size()));
    CHECK(std::memcmp(got.data(), dst.data(), dst.size()) == 0);
    /* ARGB little-endian word 0xAARRGGBB: bytes B,G,R,ff */
    CHECK_EQ(got[3], 0xff);
    CHECK_EQ(got[19], 0xff);
}

static void test_invalid_configs(IspModule &isp, SimpleMemory &mem)
{
    (void)mem;
    struct Case {
        uint32_t src, dst, w, h, sstride, dstride, sfmt, dfmt, cfg;
    };
    const Case cases[] = {
        {0x80001000u, 0x80002000u, 2, 2, 6, 6, 2, 0, 1},      /* format */
        {0x80001000u, 0x80002000u, 2, 2, 8, 6, 1, 0, 1},      /* 1 -> 0 */
        {0x80001000u, 0x80002000u, 0, 2, 6, 6, 0, 0, 1},      /* zero dim */
        {0x80001000u, 0x80002000u, 257, 2, 771, 771, 0, 0, 1},/* > max dim */
        {0x80001000u, 0x80002000u, 2, 2, 5, 6, 0, 0, 1},      /* stride small */
        {0xffffffffu, 0x80002000u, 2, 2, 16, 6, 0, 0, 1},     /* addr overflow */
        {0x80001000u, 0x80002000u, 2, 2, 6, 6, 0, 0, 0},      /* config 0 */
    };
    for (const Case &c : cases) {
        config_isp(isp, c.src, c.dst, c.w, c.h, c.sstride, c.dstride,
                   c.sfmt, c.dfmt, c.cfg);
        isp.write_reg(0x24, 1);
        CHECK_EQ(isp.read_reg(0x28), 2u);
        CHECK_EQ(isp.read_reg(0x30) & 2u, 2u);
        CHECK(isp.state() == IpJobState::Error);
    }

    /* stride above configured max (limit is a configurable model limit) */
    isp.reset();
    isp.set_limits(256, 64);
    config_isp(isp, 0x80001000u, 0x80002000u, 2, 2, 68, 68, 0, 0);
    isp.write_reg(0x24, 1);
    CHECK_EQ(isp.read_reg(0x28), 2u);
    isp.set_limits(256, 1024);

    /* frame-byte and total-pixel caps */
    isp.reset();
    isp.set_limits(256, 1024, 64, 65536);
    config_isp(isp, 0x80001000u, 0x80002000u, 8, 8, 24, 24, 0, 0);
    isp.write_reg(0x24, 1);
    CHECK_EQ(isp.read_reg(0x28), 2u);
    isp.reset();
    isp.set_limits(256, 1024, 1u << 20, 16);
    config_isp(isp, 0x80001000u, 0x80002000u, 8, 4, 24, 24, 0, 0);
    isp.write_reg(0x24, 1);
    CHECK_EQ(isp.read_reg(0x28), 2u);
    isp.set_limits(256, 1024, 1u << 20, 65536);
}

static void test_missing_memory(IspModule &no_mem)
{
    no_mem.reset();
    config_isp(no_mem, 0x80001000u, 0x80002000u, 2, 2, 6, 6, 0, 0);
    no_mem.write_reg(0x24, 1);
    CHECK_EQ(no_mem.read_reg(0x28), 2u);
    CHECK_EQ(no_mem.read_reg(0x30) & 2u, 2u);
    CHECK(no_mem.state() == IpJobState::Error);
}

static void test_dma_failures(IspModule &isp, SelectFailMemory &mem)
{
    uint8_t src[24] = {};
    CHECK(mem.write(0x80001000u, src, sizeof(src)));

    mem.read_fail_enabled = true;
    mem.fail_read_lo = 0x80001000u;
    mem.fail_read_hi = 0x80001100u;
    config_isp(isp, 0x80001000u, 0x80002000u, 4, 2, 12, 12, 0, 0);
    isp.write_reg(0x24, 1);
    CHECK_EQ(isp.read_reg(0x28), 2u);
    CHECK_EQ(isp.read_reg(0x30) & 2u, 2u);
    mem.read_fail_enabled = false;

    mem.write_fail_enabled = true;
    mem.fail_write_lo = 0x80002000u;
    mem.fail_write_hi = 0x80002100u;
    isp.reset();
    config_isp(isp, 0x80001000u, 0x80002000u, 4, 2, 12, 12, 0, 0);
    isp.write_reg(0x24, 1);
    CHECK_EQ(isp.read_reg(0x28), 2u);
    CHECK_EQ(isp.read_reg(0x30) & 2u, 2u);
    mem.write_fail_enabled = false;
}

static void test_irq_semantics(IspModule &isp, SimpleMemory &mem)
{
    uint8_t src[12] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
    CHECK(mem.write(0x80001000u, src, sizeof(src)));

    isp.reset();
    int cb_count = 0;
    bool cb_irq = false;
    isp.on_irq_change = [&]() {
        cb_count++;
        cb_irq = isp.irq();
    };

    isp.write_reg(0x2c, 2); /* enable error only */
    CHECK_EQ(isp.read_reg(0x2c), 2u);
    /* Invalid config: error latches IRQ status bit 1 */
    config_isp(isp, 0x80001000u, 0x80002000u, 2, 2, 5, 6, 0, 0);
    isp.write_reg(0x24, 1);
    CHECK_EQ(isp.read_reg(0x28), 2u);
    CHECK_EQ(isp.read_reg(0x30), 2u);
    CHECK(isp.irq());
    CHECK(cb_irq);
    CHECK(cb_count > 0);
    isp.write_reg(0x34, 2);
    CHECK_EQ(isp.read_reg(0x30), 0u);
    CHECK(!isp.irq());
    CHECK(isp.state() == IpJobState::Idle);

    /* IRQ latch retention: prior ERROR + later DONE coexist until W1C */
    config_isp(isp, 0x80001000u, 0x80002000u, 2, 2, 5, 6, 0, 0);
    isp.write_reg(0x24, 1); /* error again */
    CHECK_EQ(isp.read_reg(0x30), 2u);
    isp.write_reg(0x2c, 3); /* enable both */
    config_isp(isp, 0x80001000u, 0x80002000u, 2, 2, 6, 6, 0, 0);
    isp.write_reg(0x24, 1); /* success */
    CHECK_EQ(isp.read_reg(0x28), 1u);
    CHECK_EQ(isp.read_reg(0x30), 3u);
    CHECK(isp.irq());
    isp.write_reg(0x34, 1);
    CHECK_EQ(isp.read_reg(0x30), 2u);
    CHECK(isp.irq());
    isp.write_reg(0x34, 2);
    CHECK_EQ(isp.read_reg(0x30), 0u);
    CHECK(!isp.irq());

    isp.reset();
    CHECK_EQ(isp.read_reg(0x28), 0u);
    CHECK_EQ(isp.read_reg(0x30), 0u);
    CHECK_EQ(isp.read_reg(0x2c), 0u);
    isp.on_irq_change = nullptr;
}

static void test_timed_profile(IspModule &timed, SimpleMemory &mem,
                               const TimingParams &tp)
{
    uint8_t src[48];
    for (size_t i = 0; i < sizeof(src); i++) {
        src[i] = static_cast<uint8_t>(i + 1);
    }
    CHECK(mem.write(0x80001000u, src, sizeof(src)));
    std::memset(src, 0, sizeof(src));
    /* input is 4x2 RGB888 with stride 16; dest stride 16 */
    uint8_t expected_dst[32];
    std::memset(expected_dst, 0, sizeof(expected_dst));
    for (int y = 0; y < 2; y++) {
        for (int x = 0; x < 4; x++) {
            memcpy(expected_dst + y * 16 + x * 3,
                   src + y * 16 + x * 3, 3);
        }
    }
    /* Build source pattern again after memset(src,0) above */
    for (int y = 0; y < 2; y++) {
        for (int x = 0; x < 4; x++) {
            int base = y * 16 + x * 3;
            /* The pattern originally written at src[i]=i+1 is restored by
               reading it back from memory. */
            (void)base;
        }
    }
    uint8_t src_read[48];
    CHECK(mem.read(0x80001000u, src_read, sizeof(src_read)));
    std::memset(expected_dst, 0, sizeof(expected_dst));
    for (int y = 0; y < 2; y++) {
        std::memcpy(expected_dst + y * 16, src_read + y * 16, 12);
    }

    timed.reset();
    timed.set_profile(SimProfile::Timed);
    timed.set_timing(&tp);
    timed.set_limits(256, 1024);
    timed.write_reg(0x2c, 1); /* enable done */
    CHECK(!timed.irq());

    sc_core::sc_time t0 = sc_core::sc_time_stamp();
    sc_core::sc_time irq_time;
    bool irq_seen = false;
    bool output_present_at_irq = false;
    timed.on_irq_change = [&]() {
        if (timed.irq() && !irq_seen) {
            irq_seen = true;
            irq_time = sc_core::sc_time_stamp();
            uint8_t got[32];
            if (mem.read(0x80002000u, got, sizeof(got))) {
                output_present_at_irq =
                    std::memcmp(got, expected_dst, sizeof(got)) == 0;
            }
        }
    };

    config_isp(timed, 0x80001000u, 0x80002000u, 4, 2, 16, 16, 0, 0);
    timed.write_reg(0x24, 1);
    CHECK(timed.state() == IpJobState::Busy);
    CHECK_EQ(timed.read_reg(0x28), 0u);
    CHECK_EQ(timed.read_reg(0x30), 0u);
    CHECK(!timed.irq());

    /* START while BUSY is rejected and does not mutate the active job. */
    timed.write_reg(0x24, 1);
    CHECK(timed.state() == IpJobState::Busy);

    double expected_ns = tp.setup_ns + 2 * (
        tp.dma_fixed_ns + tp.dma_fixed_ns) + tp.completion_ns;
    sc_core::sc_time expected(expected_ns, sc_core::SC_NS);
    sc_core::sc_start(1, sc_core::SC_US);

    CHECK(timed.state() == IpJobState::Done);
    CHECK_EQ(timed.read_reg(0x28), 1u);
    CHECK_EQ(timed.read_reg(0x30), 1u);
    CHECK(timed.irq());
    CHECK(irq_seen);
    sc_core::sc_time delta = irq_time - t0;
    CHECK(delta == expected);
    CHECK(output_present_at_irq);
    CHECK(timed.last_job_time() == expected);

    uint8_t got[32];
    CHECK(mem.read(0x80002000u, got, sizeof(got)));
    CHECK(std::memcmp(got, expected_dst, sizeof(got)) == 0);
    timed.on_irq_change = nullptr;
}

static void test_reset_during_job(IspModule &timed, SimpleMemory &mem,
                                  const TimingParams &tp)
{
    timed.reset();
    timed.set_profile(SimProfile::Timed);
    timed.set_timing(&tp);
    uint8_t src[12] = {9, 8, 7, 6, 5, 4, 3, 2, 1, 0, 11, 12};
    CHECK(mem.write(0x80001000u, src, sizeof(src)));
    uint8_t before[32];
    CHECK(mem.read(0x80002000u, before, sizeof(before)));

    config_isp(timed, 0x80001000u, 0x80002000u, 4, 2, 12, 12, 0, 0);
    timed.write_reg(0x24, 1);
    CHECK(timed.state() == IpJobState::Busy);

    sc_core::sc_start(50, sc_core::SC_NS);
    timed.reset();
    sc_core::sc_start(1, sc_core::SC_US);

    CHECK(timed.state() == IpJobState::Idle);
    CHECK_EQ(timed.read_reg(0x28), 0u);
    CHECK_EQ(timed.read_reg(0x30), 0u);
    CHECK(!timed.irq());
    uint8_t after[32];
    CHECK(mem.read(0x80002000u, after, sizeof(after)));
    CHECK(std::memcmp(before, after, sizeof(before)) == 0);
}

static void test_timed_commit_and_reset(IspModule &timed, SimpleMemory &mem,
                                        const TimingParams &tp2)
{
    uint8_t src[24];
    for (size_t i = 0; i < sizeof(src); i++) {
        src[i] = static_cast<uint8_t>(i + 1);
    }
    CHECK(mem.write(0x80001000u, src, sizeof(src)));

    uint8_t sentinel[32];
    std::memset(sentinel, 0xa5, sizeof(sentinel));

    /* Case A: reset while row0 DMA-write latency is still modeled. */
    timed.reset();
    timed.set_profile(SimProfile::Timed);
    timed.set_timing(&tp2);
    timed.set_limits(256, 1024, 1u << 20, 65536);
    CHECK(mem.write(0x80002000u, sentinel, sizeof(sentinel)));
    config_isp(timed, 0x80001000u, 0x80002000u, 4, 2, 12, 12, 0, 0);
    timed.write_reg(0x24, 1);
    sc_core::sc_start(20, sc_core::SC_NS);
    uint8_t during[32];
    CHECK(mem.read(0x80002000u, during, sizeof(during)));
    CHECK(std::memcmp(during, sentinel, sizeof(sentinel)) == 0);
    timed.reset();
    sc_core::sc_start(1, sc_core::SC_US);
    CHECK(timed.state() == IpJobState::Idle);
    CHECK_EQ(timed.read_reg(0x28), 0u);
    CHECK_EQ(timed.read_reg(0x30), 0u);
    CHECK(!timed.irq());
    uint8_t after[32];
    CHECK(mem.read(0x80002000u, after, sizeof(after)));
    CHECK(std::memcmp(after, sentinel, sizeof(sentinel)) == 0);

    /* Case B: reset after row0 committed but before row1 is read/written. */
    timed.reset();
    timed.set_profile(SimProfile::Timed);
    timed.set_timing(&tp2);
    timed.set_limits(256, 1024, 1u << 20, 65536);
    CHECK(mem.write(0x80002000u, sentinel, sizeof(sentinel)));
    config_isp(timed, 0x80001000u, 0x80002000u, 4, 2, 12, 12, 0, 0);
    timed.write_reg(0x24, 1);
    sc_core::sc_start(30, sc_core::SC_NS);
    timed.reset();
    sc_core::sc_start(1, sc_core::SC_US);
    CHECK(timed.state() == IpJobState::Idle);
    CHECK_EQ(timed.read_reg(0x28), 0u);
    CHECK_EQ(timed.read_reg(0x30), 0u);
    CHECK(!timed.irq());
    CHECK(mem.read(0x80002000u, after, sizeof(after)));
    CHECK(std::memcmp(after, src, 12) == 0);
    CHECK(std::memcmp(after + 12, sentinel + 12, 20) == 0);
}

static void test_trace_and_stages()
{
    TraceSink trace(false);
    CHECK(!trace.enabled());
    trace.set_enabled(true);
    CHECK(trace.enabled());
    trace.emit({TraceEvent::JobAccepted, "isp", 1, 0, 0, 0, 0});
    trace.set_enabled(false);

    /* Stage independence: pass-through and RGB->ARGB direct checks. */
    uint8_t in_buf[6] = {1, 2, 3, 4, 5, 6};
    uint8_t out_buf[8] = {};
    IspRowView in{in_buf, 2, 6, 0};
    IspRowView out{out_buf, 2, 8, 0};
    IspStageConfig cfg{0, 0};
    PassThroughStage pass;
    CHECK(pass.process(in, out, cfg).ok);
    CHECK(std::memcmp(out_buf, in_buf, 6) == 0);

    uint8_t out_argb[8] = {};
    IspRowView out2{out_argb, 2, 8, 1};
    IspStageConfig cfg2{0, 1};
    Rgb888ToArgb8888Stage conv;
    CHECK(conv.process(in, out2, cfg2).ok);
    CHECK_EQ(out_argb[0], 3);
    CHECK_EQ(out_argb[1], 2);
    CHECK_EQ(out_argb[2], 1);
    CHECK_EQ(out_argb[3], 0xff);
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

    IspModule isp("isp", &mem);
    IspModule fail_isp("fail_isp", &fail_mem);
    IspModule timed("timed_isp", &timed_mem, &tp);
    IspModule no_mem("isp_no_mem", nullptr);
    isp.reset();
    fail_isp.reset();
    timed.reset();
    timed.set_profile(SimProfile::Timed);
    timed.set_timing(&tp);
    timed.set_limits(256, 1024);

    /* Start all SC_THREAD workers so later event notifications are received. */
    sc_core::sc_start(sc_core::SC_ZERO_TIME);

    test_passthrough_golden(isp, mem);
    test_argb_passthrough(isp, mem);
    test_rgb2argb_golden(isp, mem);
    test_invalid_configs(isp, mem);
    test_missing_memory(no_mem);
    test_dma_failures(fail_isp, fail_mem);
    test_irq_semantics(isp, mem);
    test_trace_and_stages();

    test_timed_profile(timed, timed_mem, tp);
    test_reset_during_job(timed, timed_mem, tp);
    test_timed_commit_and_reset(timed, timed_mem, tp2);

    if (failures == 0) {
        std::printf("ALL ISP TESTS PASSED\n");
        return 0;
    }
    std::fprintf(stderr, "%d test(s) FAILED\n", failures);
    return 1;
}
