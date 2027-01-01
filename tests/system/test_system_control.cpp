#include <systemc>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "infrastructure/boot_controller.h"
#include "infrastructure/clock_controller.h"
#include "infrastructure/global_timestamp.h"
#include "infrastructure/irq_aggregator.h"
#include "infrastructure/irq_router.h"
#include "infrastructure/pll_model.h"
#include "infrastructure/power_controller.h"
#include "infrastructure/reset_domain.h"
#include "ips/system/mhu.h"
#include "ips/system/system_dmac.h"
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

static void test_pll_and_clock(PllModel &pll)
{
    pll.reset();
    CHECK(pll.state() == PllState::Off);
    CHECK(pll.start());
    CHECK(pll.state() == PllState::Locking);
    pll.advance_ns(500.0);
    CHECK(pll.state() == PllState::Locking);
    CHECK(pll.current_freq_mhz() == 0.0);
    pll.advance_ns(500.0);
    CHECK(pll.state() == PllState::Locked);
    CHECK(pll.current_freq_mhz() == 1000.0);
    pll.set_target_freq_mhz(800.0);
    CHECK(pll.state() == PllState::Locking);
    pll.advance_ns(1000.0);
    CHECK(pll.state() == PllState::Locked && pll.current_freq_mhz() == 800.0);
    pll.force_fault();
    CHECK(pll.state() == PllState::Fault);
    CHECK(!pll.start());
    pll.clear_fault();
    CHECK(pll.state() == PllState::Off);

    ClockController clocks;
    CHECK(clocks.exists("app_clk") && clocks.exists("ddr_clk") &&
          clocks.exists("noc_clk") && clocks.exists("scp_clk"));
    std::string err;
    CHECK(clocks.configure_domain("app_clk", 2.5, &err));
    CHECK(clocks.period_ns("app_clk") == 2.5);
    CHECK(!clocks.configure_domain("app_clk", 0.0, &err));
    // Clock-off blocks admission.
    CHECK(clocks.set_enabled("app_clk", false, &err));
    CHECK(!clocks.admit("app_clk", &err));
    CHECK(err == "CLOCK_OFF");
    CHECK(clocks.bind_ip("isp", "app_clk", &err));
    CHECK(!clocks.admit_ip("isp", &err));
    // Enabling requires a locked PLL once attached.
    PllModel clk_pll;
    clocks.attach_pll(&clk_pll);
    CHECK(!clocks.set_enabled("app_clk", true, &err));
    CHECK(clk_pll.start());
    clk_pll.advance_ns(1000.0);
    CHECK(clocks.set_enabled("app_clk", true, &err));
    CHECK(clocks.admit_ip("isp", &err));
    // Busy clock rejects clock-off; frequency change defers to idle boundary.
    clocks.set_idle("app_clk", false);
    CHECK(!clocks.set_enabled("app_clk", false, &err));
    CHECK(clocks.request_frequency("app_clk", 4.0, &err));
    CHECK(clocks.state("app_clk") == ClockState::ChangePending);
    CHECK(clocks.period_ns("app_clk") == 2.5);
    clocks.set_idle("app_clk", true);
    CHECK(clocks.state("app_clk") == ClockState::On);
    CHECK(clocks.period_ns("app_clk") == 4.0);
}

static void test_reset_domains()
{
    ResetDomainController rc;
    std::vector<std::pair<ResetDomain, ResetPhase>> events;
    CHECK(rc.register_handler(ResetDomain::App,
        [&](ResetDomain d, ResetPhase p) { events.push_back({d, p}); }));
    CHECK(rc.register_handler(ResetDomain::Scp,
        [&](ResetDomain d, ResetPhase p) { events.push_back({d, p}); }));
    CHECK(rc.register_handler(ResetDomain::Ddr,
        [&](ResetDomain d, ResetPhase p) { events.push_back({d, p}); }));
    std::string err;
    CHECK(rc.assert_reset(ResetDomain::App, &err));
    CHECK(rc.in_reset(ResetDomain::App));
    CHECK(rc.generation(ResetDomain::App) == 1);
    CHECK(rc.generation(ResetDomain::Scp) == 0);
    CHECK(!rc.in_reset(ResetDomain::Scp));
    CHECK(!rc.admit(ResetDomain::App, &err) && err == "RESET_BLOCKED");
    CHECK(rc.admit(ResetDomain::Scp, &err));
    const std::vector<ResetPhase> expected = {
        ResetPhase::Assert, ResetPhase::GenerationBump, ResetPhase::BlockNew,
        ResetPhase::CancelUncommitted, ResetPhase::PreserveCommitted,
        ResetPhase::ClearVolatileIrq, ResetPhase::ZeroizeKeys,
        ResetPhase::RestoreClockPower, ResetPhase::Release,
    };
    CHECK(rc.release_reset(ResetDomain::App, &err));
    CHECK(!rc.in_reset(ResetDomain::App));
    CHECK(events.size() == expected.size());
    for (size_t i = 0; i < expected.size() && i < events.size(); ++i) {
        CHECK(events[i].first == ResetDomain::App);
        CHECK(events[i].second == expected[i]);
    }
    // Dependency-gated release.
    CHECK(rc.set_dependencies(ResetDomain::Ddr, {ResetDomain::Scp}, &err));
    CHECK(rc.assert_reset(ResetDomain::Scp));
    CHECK(rc.assert_reset(ResetDomain::Ddr));
    CHECK(!rc.release_reset(ResetDomain::Ddr, &err));
    CHECK(rc.release_reset(ResetDomain::Scp));
    CHECK(rc.release_reset(ResetDomain::Ddr));
    // request_reset full pulse increments generation and leaves domain usable.
    CHECK(rc.request_reset(ResetDomain::App, &err));
    CHECK(rc.generation(ResetDomain::App) == 2);
    CHECK(rc.admit(ResetDomain::App));
    CHECK(!rc.set_dependencies(ResetDomain::App, {ResetDomain::App}, &err));
}

static void test_power_and_admission(ClockController &clocks)
{
    PowerController pw;
    std::string err;
    CHECK(pw.state("VDD") == PowerState::On);
    CHECK(pw.state("VDD_NPU") == PowerState::On);
    CHECK(pw.configure_retention_sram("VDD_NPU", true, &err));
    CHECK(pw.configure_retention_sram("VDD_SAIL", false, &err));
    CHECK(pw.request_state("VDD_NPU", PowerState::Off, &err));
    CHECK(pw.state("VDD_NPU") == PowerState::Transition);
    CHECK(!pw.admit("VDD_NPU", &err) && err == "POWER_TRANSITION");
    pw.advance_ns(50.0);
    CHECK(pw.state("VDD_NPU") == PowerState::Transition);
    pw.advance_ns(50.0);
    CHECK(pw.state("VDD_NPU") == PowerState::Off);
    CHECK(!pw.admit("VDD_NPU", &err) && err == "POWER_OFF");
    CHECK(!pw.retention_sram_intact("VDD_NPU"));
    CHECK(pw.trigger_wakeup("VDD_NPU", &err));
    pw.advance_ns(100.0);
    CHECK(pw.state("VDD_NPU") == PowerState::On);
    CHECK(!pw.retention_sram_intact("VDD_NPU")); // Off lost retention

    // Retention preserves SRAM only when configured and not previously lost.
    pw.reset();
    CHECK(pw.retention_sram_intact("VDD_NPU"));
    CHECK(pw.request_state("VDD_NPU", PowerState::Retention, &err));
    pw.advance_ns(100.0);
    CHECK(pw.state("VDD_NPU") == PowerState::Retention);
    CHECK(pw.retention_sram_intact("VDD_NPU"));
    CHECK(pw.request_state("VDD_NPU", PowerState::On, &err));
    pw.advance_ns(100.0);
    CHECK(pw.request_state("VDD_SAIL", PowerState::Retention, &err));
    pw.advance_ns(100.0);
    CHECK(!pw.retention_sram_intact("VDD_SAIL"));

    // Illegal access fault + IRQ; clear_irq.
    CHECK(pw.irq_status() == 0);
    pw.record_illegal_access("VDD_SCP");
    CHECK(pw.state("VDD_SCP") == PowerState::Fault);
    CHECK(pw.irq() && (pw.irq_status() & (1u << 3)) != 0);
    pw.clear_irq();
    CHECK(!pw.irq());
    // Cannot leave FAULT until reset; reset restores On.
    CHECK(!pw.request_state("VDD_SCP", PowerState::On, &err));
    pw.reset();
    CHECK(pw.state("VDD_SCP") == PowerState::On);

    // Fabric admission hook: POWER_OFF / CLOCK_OFF explicit errors.
    SocAddressMap map;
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
    CHECK(map.add_region(dram, &err));
    SparseMemory target(0x80000000ull, 0x10000ull);
    MemoryService mem(&map);
    CHECK(mem.attach_target("dram", &target, &err));
    DmaFabric fabric(map, mem);
    SystemDmaAdmission hook(&clocks, &pw);
    fabric.set_firewall_hook(&hook);
    CHECK(clocks.bind_master(2, "app_clk", &err));
    CHECK(pw.bind_master(2, "VDD_NPU", &err));
    CHECK(clocks.bind_master(3, "ddr_clk", &err));
    CHECK(pw.bind_master(3, "VDD_SAIL", &err));

    auto make_req = [&](uint16_t master) {
        DmaRequest r;
        r.command = DmaCommand::Write;
        r.address = 0x80000000ull;
        r.length = 4;
        r.payload = std::make_shared<DmaPayload>(4, uint8_t{1});
        r.attributes.logical_master_id = master;
        r.attributes.stream_id = 0x10;
        r.attributes.access_type = DmaAccessType::Write;
        r.attributes.security = SecurityState::NonSecure;
        r.attributes.privilege = PrivilegeLevel::Privileged;
        return r;
    };
    CHECK(pw.request_state("VDD_NPU", PowerState::Off, &err));
    pw.advance_ns(100.0);
    CHECK(fabric.submit(make_req(2)).error == DmaError::PowerOff);
    CHECK(fabric.submit(make_req(3)).error == DmaError::Ok);
    CHECK(clocks.set_enabled("ddr_clk", false, &err));
    CHECK(fabric.submit(make_req(3)).error == DmaError::ClockOff);
    CHECK(clocks.set_enabled("ddr_clk", true, &err));
    CHECK(fabric.submit(make_req(3)).error == DmaError::Ok);
}

static void test_boot_mhu_irq()
{
    BootSequenceController boot;
    std::string err;
    std::vector<std::string> ran;
    CHECK(boot.add_step({"a", {}, [&]() { ran.push_back("a"); return true; }}, &err));
    CHECK(boot.add_step({"b", {"a"}, [&]() { ran.push_back("b"); return true; }}, &err));
    CHECK(boot.add_step({"c", {"b"}, [&]() { ran.push_back("c"); return true; }}, &err));
    CHECK(!boot.add_step({"a", {}, [&]() { return true; }}, &err));
    CHECK(boot.run(&err));
    CHECK(boot.state() == BootState::Complete);
    CHECK((ran == std::vector<std::string>{"a", "b", "c"}));
    BootSequenceController bad;
    CHECK(bad.add_step({"x", {"missing"}, []() { return true; }}, &err));
    CHECK(!bad.run(&err) && bad.state() == BootState::Failed);
    BootSequenceController cyc;
    CHECK(cyc.add_step({"a", {"b"}, []() { return true; }}, &err));
    CHECK(cyc.add_step({"b", {"a"}, []() { return true; }}, &err));
    CHECK(!cyc.run(&err));
    BootSequenceController fail;
    CHECK(fail.add_step({"s", {}, []() { return false; }}, &err));
    CHECK(!fail.run(&err) && fail.failed_step() == "s");
    fail.reset();
    CHECK(fail.state() == BootState::Idle);

    Mhu mhu;
    CHECK(mhu.has_endpoint("APP") && mhu.has_endpoint("SCP"));
    uint32_t v = 0;
    CHECK(mhu.send("APP", "SCP", 0, 0x1234, &err));
    CHECK(mhu.channel_busy("APP", "SCP", 0));
    CHECK(mhu.irq_pending("SCP") && (mhu.irq_status("SCP") & 1u));
    CHECK(!mhu.send("APP", "SCP", 0, 0x5678, &err));
    CHECK(err == "MHU_BACKPRESSURE");
    CHECK(mhu.overflow_count("APP", "SCP") == 1);
    CHECK(mhu.receive("APP", "SCP", 0, &v, &err) && v == 0x1234);
    CHECK(!mhu.receive("APP", "SCP", 0, &v, &err) && err == "MHU_EMPTY");
    CHECK(mhu.ack("APP", "SCP", 0, &err));
    CHECK(!mhu.irq_pending("SCP"));
    CHECK(mhu.send("SCP", "SEC", 3, 0xabcd, &err));
    CHECK(mhu.send("APP", "SCP", 1, 1, &err));
    CHECK(mhu.reset_endpoint("APP"));
    CHECK(!mhu.irq_pending("APP"));
    CHECK(!mhu.channel_busy("APP", "SCP", 1));
    CHECK(mhu.channel_busy("SCP", "SEC", 3)); // reset isolation
    CHECK(!mhu.send("APP", "SCP", 4, 1, &err));
    CHECK(!mhu.send("APP", "UNKNOWN", 0, 1, &err));

    IrqRouter irq;
    CHECK(irq.sources().size() == 8);
    for (uint32_t i = 0; i < 8; ++i) {
        const IrqSource *s = irq.find(i);
        CHECK(s && s->vector == i && s->name.size() > 0);
    }
    std::string ierr;
    IrqSource lvl;
    lvl.source_id = 100;
    lvl.name = "CAMERA_FRAME";
    lvl.target_domain = "app";
    lvl.vector = 42;
    lvl.level = true;
    lvl.latch = true;
    lvl.w1c = true;
    CHECK(irq.add_source(lvl, &ierr));
    CHECK(!irq.add_source(lvl, &ierr));
    CHECK(irq.set_input(100, true));
    CHECK(irq.irq_line(100) && irq.status(100));
    CHECK(irq.set_input(100, false));
    CHECK(irq.irq_line(100)); // latched level
    CHECK(irq.clear_w1c(100));
    CHECK(!irq.irq_line(100) && !irq.status(100));
    IrqSource edge;
    edge.source_id = 101;
    edge.name = "EDGE";
    edge.target_domain = "app";
    edge.vector = 43;
    edge.level = false;
    edge.latch = true;
    edge.w1c = true;
    CHECK(irq.add_source(edge, &ierr));
    CHECK(irq.set_input(101, true));
    CHECK(irq.irq_line(101));
    CHECK(irq.set_input(101, false));
    CHECK(irq.irq_line(101)); // latched edge
    CHECK(irq.clear_w1c(101) && !irq.irq_line(101));
    IrqSource one_shot;
    one_shot.source_id = 102;
    one_shot.name = "EDGE_NOLATCH";
    one_shot.target_domain = "app";
    one_shot.vector = 44;
    one_shot.level = false;
    one_shot.latch = false;
    one_shot.w1c = true;
    CHECK(irq.add_source(one_shot, &ierr));
    CHECK(irq.set_input(102, true) && irq.irq_line(102));
    CHECK(irq.set_input(102, false) && !irq.irq_line(102));
    CHECK(irq.set_input(102, true) && irq.irq_line(102));
    // Legacy aggregator mapping remains 8 wires.
    IrqAggregator agg;
    uint32_t wire = 0;
    for (uint32_t i = 0; i < 8; ++i) {
        CHECK(agg.map_legacy(i, i, &ierr));
        CHECK(agg.wire_for(i, wire) && wire == i);
    }
    CHECK(!agg.map_legacy(0, 1, &ierr));
}

static void test_timestamp_and_dmac(GlobalTimestamp &ts)
{
    ts.reset();
    const uint64_t t0 = ts.now_ns();
    CHECK(t0 >= 100); // SystemC time advanced by AdvanceOnce (100 ns)
    CHECK(ts.capture() >= t0);
    ts.set_compare(t0);
    CHECK(ts.poll_compare());
    ts.set_compare(t0 + 1000);
    CHECK(!ts.compare_reached());
    CHECK(!ts.poll_compare());

    // System DMAC over a shared fabric.
    SocAddressMap map;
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
    std::string err;
    CHECK(map.add_region(dram, &err));
    SparseMemory target(0x80000000ull, 0x10000ull);
    MemoryService mem(&map);
    CHECK(mem.attach_target("dram", &target, &err));
    DmaFabric fabric(map, mem);
    DmaPayloadHandle p = std::make_shared<DmaPayload>(16, uint8_t{0});
    DmaRequest init;
    init.command = DmaCommand::Write;
    init.address = 0x80000000ull;
    init.length = 16;
    init.payload = p;
    init.attributes.logical_master_id = 8;
    init.attributes.access_type = DmaAccessType::Write;
    init.attributes.security = SecurityState::NonSecure;
    init.attributes.privilege = PrivilegeLevel::Privileged;
    for (uint32_t i = 0; i < 16; ++i) {
        (*p)[i] = static_cast<uint8_t>(0x40 + i);
    }
    CHECK(fabric.submit(init).ok());

    SystemDmac dmac(&fabric, 4);
    CHECK(dmac.channels() == 4);
    CHECK(!dmac.configure_channel(4, {}, &err));
    SystemDmac::ChannelConfig cfg;
    cfg.enabled = true;
    cfg.src_addr = 0x80000000u;
    cfg.dest_addr = 0x80000100u;
    cfg.length = 16;
    cfg.stream_id = 0x021;
    cfg.logical_master_id = 8;
    CHECK(dmac.configure_channel(0, cfg, &err));
    dmac.set_irq_enable(0x1);
    CHECK(dmac.start_channel(0, &err));
    CHECK(dmac.status(0).state == SystemDmac::State::Done);
    CHECK(dmac.status(0).bytes_completed == 16);
    CHECK(dmac.irq() && (dmac.irq_status() & 1u));
    uint8_t got[16] = {};
    MemoryRequest mr;
    mr.address = 0x80000100ull;
    mr.data = got;
    mr.length = 16;
    mr.attributes.initiator = MemoryInitiator::Dma;
    CHECK(mem.read(mr).ok());
    for (uint32_t i = 0; i < 16; ++i) {
        CHECK(got[i] == static_cast<uint8_t>(0x40 + i));
    }
    dmac.clear_irq(1);
    CHECK(!dmac.irq());

    // Abort prevents transfer.
    CHECK(dmac.abort_channel(1, &err));
    CHECK(dmac.configure_channel(1, cfg, &err));
    CHECK(dmac.abort_channel(1, &err));
    CHECK(!dmac.start_channel(1, &err));
    CHECK(dmac.status(1).state == SystemDmac::State::Aborted);
    // Unmapped target error propagates with explicit state/IRQ.
    SystemDmac::ChannelConfig bad = cfg;
    bad.dest_addr = 0x70000000u;
    CHECK(dmac.configure_channel(2, bad, &err));
    CHECK(!dmac.start_channel(2, &err));
    CHECK(dmac.status(2).state == SystemDmac::State::Error);
    CHECK(dmac.status(2).error == DmaError::RangeError);
    CHECK((dmac.irq_status() & (1u << 2)) != 0);
    dmac.reset();
    CHECK(dmac.irq_status() == 0 && dmac.status(0).state == SystemDmac::State::Idle);
}

int sc_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    AdvanceOnce adv("advance");
    sc_core::sc_start(); // runs to 100 ns and exits when no events remain
    PllModel pll;
    ClockController clocks;
    GlobalTimestamp ts;
    test_pll_and_clock(pll);
    test_reset_domains();
    test_power_and_admission(clocks);
    test_boot_mhu_irq();
    test_timestamp_and_dmac(ts);
    if (failures) {
        std::fprintf(stderr, "SYSTEM CONTROL TESTS FAILED: %d\n", failures);
        return 1;
    }
    std::printf("ALL SYSTEM CONTROL TESTS PASSED\n");
    return 0;
}
