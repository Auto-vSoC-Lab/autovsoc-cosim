#include <systemc>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "infrastructure/global_timestamp.h"
#include "infrastructure/reset_domain.h"
#include "ips/peripheral/gpio.h"
#include "ips/peripheral/i2c.h"
#include "ips/peripheral/io_dmac.h"
#include "ips/peripheral/pinmux.h"
#include "ips/peripheral/spi.h"
#include "ips/peripheral/timer.h"
#include "ips/peripheral/watchdog.h"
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

struct AdvanceOnce : sc_core::sc_module {
    SC_HAS_PROCESS(AdvanceOnce);
    explicit AdvanceOnce(sc_core::sc_module_name nm) : sc_core::sc_module(nm)
    {
        SC_THREAD(run);
    }
    void run() { wait(100, sc_core::SC_NS); }
};

static void test_i2c_spi()
{
    I2cController i2c(0);
    CHECK(i2c.bus() == 0);
    std::string err;
    std::vector<uint8_t> regs(16, 0);
    auto dev = [&](I2cTransaction &tx) {
        if (tx.reg >= regs.size()) return false;
        if (tx.read) {
            tx.data = { regs[tx.reg] };
        } else if (!tx.data.empty()) {
            regs[tx.reg] = tx.data[0];
        }
        return true;
    };
    CHECK(!i2c.attach_device(0, dev, &err));
    CHECK(i2c.attach_device(0x50, dev, &err));
    CHECK(!i2c.attach_device(0x50, dev, &err));
    I2cTransaction tx;
    tx.address = 0x50;
    tx.reg = 3;
    tx.data = { 0xab };
    CHECK(i2c.transfer(tx, &err));
    tx.read = true;
    tx.data.clear();
    CHECK(i2c.transfer(tx, &err) && tx.data.size() == 1 && tx.data[0] == 0xab);
    tx.read = false;
    tx.address = 0x51;
    CHECK(!i2c.transfer(tx, &err) && err == "I2C_NACK");
    CHECK(i2c.nacks() == 1);
    tx.address = 0x50;
    tx.reg = 20;
    CHECK(!i2c.transfer(tx, &err) && err == "I2C_NACK");
    i2c.set_force_timeout(true);
    tx.reg = 3;
    CHECK(!i2c.transfer(tx, &err) && err == "I2C_TIMEOUT");
    CHECK(i2c.timeouts() == 1 && i2c.transfers() == 5);
    i2c.reset();
    CHECK(i2c.timeouts() == 0 && i2c.transfers() == 0);
    i2c.detach_all();

    SpiController spi;
    CHECK(spi.configure(8, &err) && spi.line_count() == 8);
    CHECK(!spi.configure(3, &err));
    std::vector<uint8_t> out;
    CHECK(spi.configure(1, &err));
    CHECK(!spi.transfer({ 1, 2 }, out, &err) && err == "NO_DEVICE");
    spi.attach_device([](const std::vector<uint8_t> &in,
                         std::vector<uint8_t> &r) {
        r.resize(in.size());
        for (size_t i = 0; i < in.size(); ++i) r[i] = in[i] ^ 0x5a;
        return true;
    });
    CHECK(spi.transfer({ 1, 2, 3 }, out, &err));
    CHECK(out.size() == 3 && out[0] == (1 ^ 0x5a) && out[2] == (3 ^ 0x5a));
    CHECK(spi.frames() == 1);
    CHECK(!spi.transfer({}, out, &err) && err == "BAD_FRAME");
    spi.reset();
    CHECK(spi.frames() == 0 && spi.line_count() == 1);
}

static void test_gpio_pinmux()
{
    GpioController gpio;
    CHECK(gpio.configure_pin(3, true));
    gpio.write_pins(1u << 3, 1u << 3);
    CHECK(gpio.read_pins() & (1u << 3));
    CHECK(!gpio.configure_pin(32, true));
    CHECK(!gpio.configure_pin(4, false, static_cast<GpioController::Trigger>(9)));
    CHECK(gpio.configure_pin(5, false, GpioController::Trigger::Rising, true));
    gpio.set_input(0);
    gpio.set_input(1u << 5);
    CHECK((gpio.irq_status() & (1u << 5)) != 0 && gpio.irq());
    gpio.set_input(1u << 5); // no second rising latch issue
    CHECK((gpio.irq_status() & (1u << 5)) != 0);
    gpio.clear_irq(1u << 5);
    CHECK(!gpio.irq());
    gpio.set_pin_function(5, "i2c0_sda");
    CHECK(std::string(gpio.pin_function(5)) == "i2c0_sda");
    CHECK(gpio.pin_function(6) == nullptr);
    gpio.reset();
    CHECK(gpio.read_pins() == 0 && gpio.irq_status() == 0);

    PinMux mux;
    std::string err;
    CHECK(mux.set_function(1, "uart0_tx", &err));
    CHECK(mux.set_function(1, "uart0_tx", &err));
    CHECK(mux.is_assigned(1) && mux.function(1) == "uart0_tx");
    CHECK(!mux.set_function(1, "uart0_rx", &err) && err == "PIN_CONFLICT");
    CHECK(!mux.set_function(2, "uart0_tx", &err) && err == "FUNCTION_CONFLICT");
    CHECK(mux.conflicts() == 2);
    CHECK(!mux.set_function(32, "x", &err) && err == "BAD_CONFIG");
    CHECK(mux.release(1));
    CHECK(!mux.is_assigned(1));
    CHECK(mux.set_function(2, "uart0_tx", &err));
    mux.reset();
    CHECK(!mux.is_assigned(2) && mux.conflicts() == 0);
}

static void test_watchdog()
{
    ResetDomainController rc;
    int app_phases = 0;
    int scp_phases = 0;
    std::string err;
    CHECK(rc.register_handler(ResetDomain::App,
        [&](ResetDomain, ResetPhase) { app_phases++; }));
    CHECK(rc.register_handler(ResetDomain::Scp,
        [&](ResetDomain, ResetPhase) { scp_phases++; }));
    Watchdog wdt(&rc, ResetDomain::App);
    CHECK(!wdt.configure(0, 0, &err) && err == "BAD_CONFIG");
    CHECK(!wdt.configure(100, 200, &err) && err == "BAD_CONFIG");
    CHECK(!wdt.enable(true, &err) && err == "NOT_CONFIGURED");
    CHECK(wdt.configure(100, 20, &err));
    CHECK(!wdt.kick(&err) && err == "NOT_ENABLED");
    CHECK(wdt.enable(true, &err));
    wdt.advance_ns(50);
    CHECK(wdt.kick(&err)); // >= window
    wdt.advance_ns(99);
    CHECK(!wdt.timed_out());
    wdt.advance_ns(1);
    CHECK(wdt.timed_out());
    CHECK(rc.generation(ResetDomain::App) == 1);
    CHECK(rc.generation(ResetDomain::Scp) == 0);
    CHECK(app_phases == 9 && scp_phases == 0);
    // Window violation also asks only configured domain.
    wdt.reset();
    CHECK(wdt.configure(100, 20, &err));
    CHECK(wdt.enable(true, &err));
    wdt.advance_ns(10);
    CHECK(!wdt.kick(&err) && err == "WINDOW_VIOLATION");
    CHECK(wdt.window_violations() == 1);
    CHECK(rc.generation(ResetDomain::App) == 2);
    CHECK(rc.generation(ResetDomain::Scp) == 0);
    wdt.reset();
    CHECK(wdt.timeout_count() == 0 && wdt.window_violations() == 0);
}

static void test_timer(SystemTimer &timer, GlobalTimestamp &ts)
{
    CHECK(timer.period_ns() == 50);
    CHECK(timer.running());
    CHECK(timer.poll()); // 100ns elapsed, 50ns periodic due
    CHECK(timer.events() == 1);
    CHECK(!timer.poll());
    CHECK(ts.capture() >= 100);
    timer.stop();
    CHECK(!timer.poll());
    timer.reset();
    CHECK(timer.period_ns() == 0 && timer.events() == 0);
}

static void test_io_dmac()
{
    SocAddressMap map;
    std::string err;
    AddressRegion dram;
    dram.id = "dram"; dram.name = "DRAM";
    dram.base = 0x80000000ull; dram.size = 0x10000ull;
    dram.kind = RegionKind::Ram; dram.owner = "qemu";
    dram.cpu_access = "rw"; dram.dma_access = "rw";
    dram.backend = "qemu_ram"; dram.security_policy = "none";
    dram.reset_policy = "ddr"; dram.mapping_owner = "qemu_machine";
    CHECK(map.add_region(dram, &err));
    SparseMemory target(0x80000000ull, 0x10000ull);
    MemoryService mem(&map);
    CHECK(mem.attach_target("dram", &target, &err));
    DmaFabric fabric(map, mem);
    uint8_t src[4] = { 7, 8, 9, 10 };
    MemoryRequest wr;
    wr.address = 0x80000000ull;
    wr.data = src;
    wr.length = 4;
    wr.attributes.initiator = MemoryInitiator::Dma;
    CHECK(mem.write(wr).ok());
    IoDmac dma(&fabric, 4);
    CHECK(dma.channels() == 4);
    CHECK(dma.configure_transfer(0, 0x80000000u, 0x80000100u, 4, &err));
    CHECK(dma.start_channel(0, &err));
    uint8_t out[4] = {};
    MemoryRequest rd;
    rd.address = 0x80000100ull;
    rd.data = out;
    rd.length = 4;
    rd.attributes.initiator = MemoryInitiator::Dma;
    CHECK(mem.read(rd).ok());
    CHECK(std::memcmp(src, out, 4) == 0);
}

int sc_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    GlobalTimestamp ts;
    SystemTimer timer(&ts);
    AdvanceOnce adv("advance");
    // Timer starts at simulation time 0; sc_start advances to 100 ns.
    CHECK(timer.configure(50, true, nullptr));
    timer.start();
    sc_core::sc_start();
    test_i2c_spi();
    test_gpio_pinmux();
    test_watchdog();
    test_timer(timer, ts);
    test_io_dmac();
    if (failures) {
        std::fprintf(stderr, "PERIPHERAL TESTS FAILED: %d\n", failures);
        return 1;
    }
    std::printf("ALL PERIPHERAL TESTS PASSED\n");
    return 0;
}
