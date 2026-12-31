#include <systemc>
#include <cstdio>
#include <cstring>
#include <vector>

#include "common/ip_state.h"
#include "common/ip_timing.h"
#include "common/register_access.h"
#include "common/irq_controller.h"
#include "common/dma_channel.h"
#include "common/dma_master_registry.h"
#include "common/secure_buffer.h"
#include "common/trace.h"
#include "infrastructure/soc_config.h"
#include "infrastructure/clock_domains.h"
#include "infrastructure/reset_controller.h"
#include "infrastructure/device_map.h"
#include "ips/isp/isp_registers.h"
#include "ips/ldc/ldc_registers.h"
#include "ips/sip/sip_registers.h"
#include "bridge_tlm.h"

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

struct DummyReg {
    uint32_t v = 0;
    uint32_t read_reg(uint32_t off)
    {
        return off == 0 ? v : 0;
    }
    void write_reg(uint32_t off, uint32_t x)
    {
        if (off == 0) {
            v = x;
        }
    }
};

struct MockMemory : SecureMemory {
    std::vector<uint8_t> data;
    int tx_count = 0;
    int fail_on_tx = -1;

    explicit MockMemory(size_t sz) : data(sz, 0)
    {
    }

    bool touch()
    {
        int i = tx_count++;
        return !(fail_on_tx >= 0 && i == fail_on_tx);
    }

    bool read(uint32_t, void *, size_t) override
    {
        return touch();
    }

    bool write(uint32_t, const void *, size_t) override
    {
        return touch();
    }
};

static void set_payload(tlm::tlm_generic_payload &t, tlm::tlm_command cmd,
                        uint64_t addr, unsigned char *data, unsigned len)
{
    t.set_command(cmd);
    t.set_address(addr);
    t.set_data_ptr(data);
    t.set_data_length(len);
    t.set_streaming_width(len);
    t.set_byte_enable_ptr(nullptr);
    t.set_byte_enable_length(0);
    t.set_response_status(tlm::TLM_INCOMPLETE_RESPONSE);
}

static void test_bridge()
{
    DummyReg reg;
    RegTlmBridge<DummyReg> br("br", &reg, 0x1000, 0x100);
    unsigned char data[8] = {0x44, 0x33, 0x22, 0x11, 0, 0, 0, 0};
    tlm::tlm_generic_payload t;
    sc_core::sc_time delay = sc_core::SC_ZERO_TIME;

    set_payload(t, tlm::TLM_IGNORE_COMMAND, 0x1000, data, 4);
    br.b_transport(t, delay);
    CHECK_EQ(t.get_response_status(), tlm::TLM_COMMAND_ERROR_RESPONSE);

    set_payload(t, tlm::TLM_WRITE_COMMAND, 0x1000, nullptr, 4);
    br.b_transport(t, delay);
    CHECK_EQ(t.get_response_status(), tlm::TLM_GENERIC_ERROR_RESPONSE);

    set_payload(t, tlm::TLM_WRITE_COMMAND, 0x1000, data, 2);
    br.b_transport(t, delay);
    CHECK_EQ(t.get_response_status(), tlm::TLM_GENERIC_ERROR_RESPONSE);

    set_payload(t, tlm::TLM_WRITE_COMMAND, 0x1000, data, 8);
    br.b_transport(t, delay);
    CHECK_EQ(t.get_response_status(), tlm::TLM_GENERIC_ERROR_RESPONSE);

    set_payload(t, tlm::TLM_WRITE_COMMAND, 0x1001, data, 4);
    br.b_transport(t, delay);
    CHECK_EQ(t.get_response_status(), tlm::TLM_ADDRESS_ERROR_RESPONSE);

    set_payload(t, tlm::TLM_WRITE_COMMAND, 0x0ffc, data, 4);
    br.b_transport(t, delay);
    CHECK_EQ(t.get_response_status(), tlm::TLM_ADDRESS_ERROR_RESPONSE);

    set_payload(t, tlm::TLM_WRITE_COMMAND, 0x1100, data, 4);
    br.b_transport(t, delay);
    CHECK_EQ(t.get_response_status(), tlm::TLM_ADDRESS_ERROR_RESPONSE);

    set_payload(t, tlm::TLM_WRITE_COMMAND, ~0ULL - 3, data, 4);
    br.b_transport(t, delay);
    CHECK_EQ(t.get_response_status(), tlm::TLM_ADDRESS_ERROR_RESPONSE);

    set_payload(t, tlm::TLM_WRITE_COMMAND, 0x1000, data, 4);
    t.set_byte_enable_ptr(data);
    t.set_byte_enable_length(4);
    br.b_transport(t, delay);
    CHECK_EQ(t.get_response_status(), tlm::TLM_BYTE_ENABLE_ERROR_RESPONSE);

    set_payload(t, tlm::TLM_WRITE_COMMAND, 0x1000, data, 4);
    t.set_streaming_width(8);
    br.b_transport(t, delay);
    CHECK_EQ(t.get_response_status(), tlm::TLM_BURST_ERROR_RESPONSE);

    /* Explicit little-endian encode/decode: 0x11223344 -> 44 33 22 11. */
    set_payload(t, tlm::TLM_WRITE_COMMAND, 0x1000, data, 4);
    br.b_transport(t, delay);
    CHECK_EQ(t.get_response_status(), tlm::TLM_OK_RESPONSE);
    CHECK_EQ(reg.v, 0x11223344u);

    unsigned char out[4] = {0, 0, 0, 0};
    set_payload(t, tlm::TLM_READ_COMMAND, 0x1000, out, 4);
    br.b_transport(t, delay);
    CHECK_EQ(t.get_response_status(), tlm::TLM_OK_RESPONSE);
    CHECK_EQ(out[0], 0x44);
    CHECK_EQ(out[1], 0x33);
    CHECK_EQ(out[2], 0x22);
    CHECK_EQ(out[3], 0x11);

    /* Reserved offset: read 0, write ignored. */
    set_payload(t, tlm::TLM_WRITE_COMMAND, 0x1040, data, 4);
    br.b_transport(t, delay);
    CHECK_EQ(t.get_response_status(), tlm::TLM_OK_RESPONSE);
    CHECK_EQ(reg.v, 0x11223344u);
    unsigned char reserved[4] = {0xff, 0xff, 0xff, 0xff};
    set_payload(t, tlm::TLM_READ_COMMAND, 0x1040, reserved, 4);
    br.b_transport(t, delay);
    CHECK_EQ(t.get_response_status(), tlm::TLM_OK_RESPONSE);
    CHECK_EQ(reserved[0], 0);
    CHECK_EQ(reserved[3], 0);

    /* Incoming delay is preserved; register access delay is added. */
    TimingParams timing;
    timing.reg_access_ns = 10.0;
    RegTlmBridge<DummyReg> br_t("br_t", &reg, 0x1000, 0x100, nullptr, &timing);
    delay = sc_core::sc_time(5, sc_core::SC_NS);
    set_payload(t, tlm::TLM_READ_COMMAND, 0x1000, out, 4);
    br_t.b_transport(t, delay);
    CHECK(delay == sc_core::sc_time(15, sc_core::SC_NS));
}

static void test_dma()
{
    MockMemory mem(0x10000);
    DmaChannel ch(&mem, 4096);
    std::vector<uint8_t> buf(4097, 0);

    DmaResult r = ch.read(0, nullptr, 4);
    CHECK(r.error == DmaError::NullBuffer);

    r = ch.read(0, nullptr, 0);
    CHECK(r.ok());
    CHECK_EQ(r.bytes, 0);
    CHECK_EQ(mem.tx_count, 0);

    r = ch.read(0xffffffffu, buf.data(), 4);
    CHECK(r.error == DmaError::RangeError);

    /* Subtraction-based 32-bit boundary validation. */
    CHECK(DmaChannel::range_ok(0, 0x100000000ULL));
    CHECK(DmaChannel::range_ok(0xffffffffu, 1));
    CHECK(!DmaChannel::range_ok(0xffffffffu, 2));
    CHECK(!DmaChannel::range_ok(0x100000000ULL, 0));
    CHECK(!DmaChannel::range_ok(0x100000000ULL, 1));
    CHECK(!DmaChannel::range_ok(0, ~0ULL));
    CHECK(!DmaChannel::range_ok(1, ~0ULL));
    CHECK(!DmaChannel::range_ok(0, SIZE_MAX));

    r = ch.read(0, buf.data(), 4097);
    CHECK(r.ok());
    CHECK_EQ(r.bytes, 4097);
    CHECK_EQ(mem.tx_count, 2);

    mem.tx_count = 0;
    mem.fail_on_tx = 1;
    r = ch.write(0, buf.data(), 4097);
    CHECK(r.error == DmaError::BusError);
    CHECK_EQ(r.bytes, 4096);
    CHECK_EQ(mem.tx_count, 2);
    mem.fail_on_tx = -1;

    DmaChannel none(nullptr, 4096);
    r = none.read(0, buf.data(), 4);
    CHECK(r.error == DmaError::ConfigError);

    TimingParams tp;
    tp.dma_fixed_ns = 10.0;
    tp.dma_bytes_per_sec = 1e9;
    DmaChannel ch_t(&mem, 4096, &tp);
    r = ch_t.read(0, buf.data(), 100);
    CHECK(r.ok());
    CHECK(r.delay == sc_core::sc_time(110, sc_core::SC_NS));

    TimingParams sp;
    sp.process_work_units_per_sec = 1e6;
    CHECK(stage_delay(1000, sp) == sc_core::sc_time(1000000, sc_core::SC_NS));
}

static void test_misc()
{
    IrqController irq;
    irq.latch(1);
    CHECK(!irq.irq());
    irq.set_enable(1);
    CHECK(irq.irq());
    irq.clear_w1c(1);
    CHECK(!irq.irq());
    irq.latch(4);
    CHECK(!irq.irq());
    irq.set_enable(7);
    CHECK(irq.irq());
    irq.reset();
    CHECK(!irq.irq());
    CHECK_EQ(irq.status(), 0);
    CHECK_EQ(irq.enable(), 0);

    IpGeneration g;
    CHECK(g.current(0));
    CHECK_EQ(g.bump(), 1);
    CHECK(!g.current(0));
    CHECK(g.current(1));

    CHECK(find_dma_master("system") != nullptr);
    CHECK_EQ(find_dma_master("system")->qemu_master_id, 0);
    CHECK_EQ(find_dma_master("isp")->qemu_master_id, 2);
    CHECK_EQ(find_dma_master("ldc")->qemu_master_id, 3);
    CHECK(find_dma_master("other") == nullptr);

    CHECK_EQ(device_mmio_base(1), 0x24000000ULL);
    CHECK_EQ(device_mmio_base(5), 0x22100000ULL);
    CHECK_EQ(device_mmio_size(6), 0x1000ULL);
    CHECK(find_device(99) == nullptr);
    CHECK_EQ(device_map_count(), 6);

    CHECK_EQ(clock_domain_count(), 4);

    ResetController rc;
    int calls = 0;
    uint32_t reset_id = 0;
    rc.set_on_reset([&](uint32_t id) { reset_id = id; });
    rc.register_device(1, [&]() { calls++; });
    CHECK(rc.reset_module(1));
    CHECK_EQ(calls, 1);
    CHECK_EQ(reset_id, 1);
    CHECK(!rc.reset_module(9));

    TraceSink trace;
    CHECK(!trace.enabled());
    trace.set_enabled(true);
    CHECK(trace.enabled());
    trace.set_enabled(false);
    CHECK(std::strcmp(trace_event_name(TraceEvent::JobDone), "JOB_DONE") == 0);

    RegisterDesc desc = {0x10, "TEST", 0, RegisterAccess::RW, 0xffu, false};
    CHECK(find_register(&desc, 1, 0x10) == &desc);
    CHECK(find_register(&desc, 1, 0x14) == nullptr);
    CHECK_EQ(masked_write(0x1234, 0xffff, 0xffu), 0x12ffu);
    CHECK_EQ(w1c_apply(0x7, 0x5), 0x2u);

    unsetenv("AUTOVSOC_PROFILE");
    unsetenv("AUTOVSOC_TRACE");
    SocConfig cfg = SocConfig::from_env();
    CHECK(cfg.profile == SimProfile::Functional);
    CHECK(!cfg.trace_enabled);
    CHECK_EQ(cfg.dma_chunk, 4096u);
    CHECK_EQ(cfg.ldc_max_frame_bytes, 1u << 20);
}

static void test_register_descriptors()
{
    size_t n = 0;
    const RegisterDesc *d = IspRegisterBank::descriptors(n);
    CHECK_EQ(n, 14);
    CHECK(find_register(d, n, 0x00)->access == RegisterAccess::RW);
    CHECK(find_register(d, n, 0x24)->access == RegisterAccess::WO);
    CHECK(find_register(d, n, 0x28)->access == RegisterAccess::RO);
    CHECK(find_register(d, n, 0x34)->access == RegisterAccess::W1C);
    CHECK(find_register(d, n, 0x38) == nullptr);

    IspRegisterBank isp;
    isp.reset();
    isp.write(0x00, 0x12345678u);
    CHECK_EQ(isp.read(0x00), 0x12345678u);
    isp.write(0x28, 0x3u); /* RO: model ignores writes */
    CHECK_EQ(isp.read(0x28), 0u);
    isp.write(0x40, 0xffffffffu); /* reserved: ignored */
    CHECK_EQ(isp.read(0x40), 0u);

    d = LdcRegisterBank::descriptors(n);
    CHECK_EQ(n, 17);
    CHECK(find_register(d, n, 0x30)->access == RegisterAccess::WO);
    CHECK(find_register(d, n, 0x34)->access == RegisterAccess::RO);
    CHECK(find_register(d, n, 0x40)->access == RegisterAccess::W1C);
    LdcRegisterBank ldc;
    ldc.reset();
    ldc.write(0x28, 0xffffe000u);
    CHECK_EQ(ldc.read(0x28), 0xffffe000u);

    d = SipRegisterBank::descriptors(n);
    CHECK_EQ(n, 15);
    CHECK(find_register(d, n, 0x10)->access == RegisterAccess::WO_R);
    CHECK(find_register(d, n, 0x28)->access == RegisterAccess::RO);
    CHECK(find_register(d, n, 0x34)->access == RegisterAccess::W1C);
    SipRegisterBank sip;
    sip.reset();
    CHECK_EQ(sip.read(0x00), SipRegisterBank::kVersion);
    sip.write(0x14, 0x1234u);
    CHECK_EQ(sip.read(0x14), 0x1234u);
}

static void unset_env_all()
{
    unsetenv("AUTOVSOC_PROFILE");
    unsetenv("AUTOVSOC_TRACE");
    unsetenv("AUTOVSOC_DMA_CHUNK");
    unsetenv("AUTOVSOC_ISP_MAX_DIM");
    unsetenv("AUTOVSOC_ISP_MAX_STRIDE");
    unsetenv("AUTOVSOC_ISP_MAX_FRAME_BYTES");
    unsetenv("AUTOVSOC_ISP_MAX_PIXELS");
    unsetenv("AUTOVSOC_LDC_MAX_DIM");
    unsetenv("AUTOVSOC_LDC_MAX_STRIDE");
    unsetenv("AUTOVSOC_LDC_MAX_FRAME_BYTES");
    unsetenv("AUTOVSOC_SIP_MAX_BUF");
}

static void test_env_config()
{
    unset_env_all();
    SocConfig c = SocConfig::from_env();
    CHECK(c.profile == SimProfile::Functional);
    CHECK(!c.trace_enabled);
    CHECK_EQ(c.isp_max_pixels, 65536u);
    CHECK_EQ(c.isp_max_frame_bytes, 1u << 20);

    setenv("AUTOVSOC_TRACE", "0", 1);
    CHECK(!SocConfig::from_env().trace_enabled);
    setenv("AUTOVSOC_TRACE", "yes", 1);
    CHECK(SocConfig::from_env().trace_enabled);
    unsetenv("AUTOVSOC_TRACE");

    setenv("AUTOVSOC_PROFILE", "timed", 1);
    c = SocConfig::from_env();
    CHECK(c.profile == SimProfile::Timed);
    CHECK(c.isp.setup_ns > 0.0);
    unsetenv("AUTOVSOC_PROFILE");

    setenv("AUTOVSOC_DMA_CHUNK", "8192", 1);
    CHECK_EQ(SocConfig::from_env().dma_chunk, 8192u);
    setenv("AUTOVSOC_DMA_CHUNK", "999999999", 1);
    CHECK_EQ(SocConfig::from_env().dma_chunk, SocConfig::kHardMaxDmaChunk);
    setenv("AUTOVSOC_DMA_CHUNK", "-1", 1);
    CHECK_EQ(SocConfig::from_env().dma_chunk, 4096u);
    setenv("AUTOVSOC_DMA_CHUNK", "12abc", 1);
    CHECK_EQ(SocConfig::from_env().dma_chunk, 4096u);
    unsetenv("AUTOVSOC_DMA_CHUNK");

    setenv("AUTOVSOC_ISP_MAX_PIXELS", "999999999", 1);
    CHECK_EQ(SocConfig::from_env().isp_max_pixels,
             SocConfig::kHardMaxPixels);
    unsetenv("AUTOVSOC_ISP_MAX_PIXELS");
    setenv("AUTOVSOC_SIP_MAX_BUF", "999999999", 1);
    CHECK_EQ(SocConfig::from_env().sip_max_buf, SocConfig::kHardMaxSipBuf);
    unsetenv("AUTOVSOC_SIP_MAX_BUF");
    unset_env_all();
}

struct CleanseObserverState {
    int calls = 0;
    size_t bytes = 0;
    bool all_zero = true;
};

static void observe_cleanse(void *ctx, const uint8_t *data, size_t size)
{
    CleanseObserverState *state = static_cast<CleanseObserverState *>(ctx);
    state->calls++;
    state->bytes = size;
    for (size_t i = 0; i < size; i++) {
        if (data[i] != 0) {
            state->all_zero = false;
        }
    }
}

static void test_secure_buffer()
{
    /* Observer runs while elements are still alive, after OPENSSL_cleanse and
       before clear(), so the test never dereferences an invalidated pointer. */
    CleanseObserverState obs;
    SecureBuffer sb(16);
    sb.set_cleanse_observer(&observe_cleanse, &obs);
    for (size_t i = 0; i < sb.size(); i++) {
        sb[i] = 0x5a;
    }
    CHECK_EQ(sb[0], 0x5a);
    sb.clear();
    CHECK(sb.empty());
    CHECK(sb.data() == nullptr);
    CHECK_EQ(obs.calls, 1);
    CHECK_EQ(obs.bytes, 16u);
    CHECK(obs.all_zero);

    CleanseObserverState obs2;
    SecureBuffer sb2(8);
    sb2.set_cleanse_observer(&observe_cleanse, &obs2);
    for (size_t i = 0; i < sb2.size(); i++) {
        sb2[i] = 0xa5;
    }
    sb2.resize(4);
    CHECK_EQ(obs2.calls, 1);
    CHECK_EQ(obs2.bytes, 8u);
    CHECK(obs2.all_zero);
    CHECK_EQ(sb2.size(), 4u);
    CHECK_EQ(sb2[0], 0u);

    CleanseObserverState obs3;
    SecureBuffer src(8);
    src[0] = 0x3c;
    src.set_cleanse_observer(&observe_cleanse, &obs3);
    SecureBuffer moved(std::move(src));
    CHECK(src.empty());
    CHECK_EQ(moved[0], 0x3c);
    CHECK_EQ(obs3.calls, 0);
    moved.clear();
    CHECK_EQ(obs3.calls, 1);
    CHECK_EQ(obs3.bytes, 8u);
    CHECK(obs3.all_zero);

    /* Zero-byte DMA has no fixed overhead. */
    TimingParams tp;
    tp.dma_fixed_ns = 10.0;
    tp.dma_bytes_per_sec = 1e9;
    CHECK(dma_delay(0, tp) == sc_core::SC_ZERO_TIME);
    CHECK(dma_delay(1, tp) == sc_core::sc_time(11, sc_core::SC_NS));
}

int sc_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    test_bridge();
    test_dma();
    test_misc();
    test_register_descriptors();
    test_env_config();
    test_secure_buffer();
    if (failures == 0) {
        std::printf("ALL COMMON TESTS PASSED\n");
        return 0;
    }
    std::fprintf(stderr, "%d test(s) FAILED\n", failures);
    return 1;
}
