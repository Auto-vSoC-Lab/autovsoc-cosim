#include <systemc>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "infrastructure/power_controller.h"
#include "ips/safety/dcls.h"
#include "ips/safety/safety_dmac.h"
#include "ips/safety/safety_monitor.h"
#include "ips/safety/safety_sram.h"
#include "ips/safety/sail_subsystem.h"
#include "ips/system/mhu.h"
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

static void test_dcls()
{
    Dcls dcls;
    std::string err;
    CHECK(!dcls.configure(0, 10, DclsReaction::Irq, &err));
    CHECK(!dcls.configure(65, 10, DclsReaction::Irq, &err));
    CHECK(!dcls.configure(8, 0, DclsReaction::Irq, &err));
    CHECK(!dcls.configure(8, 2000, DclsReaction::Irq, &err));
    CHECK(!dcls.configure(8, 10, static_cast<DclsReaction>(9), &err));
    CHECK(dcls.configure(8, 4, DclsReaction::Irq, &err));
    CHECK(dcls.compare_width_bits() == 8 && dcls.compare_points() == 4);

    std::vector<DclsReaction> reactions;
    dcls.on_reaction = [&](const Dcls::FirstFault &, DclsReaction r) {
        reactions.push_back(r);
    };
    // Masking to 8 bits: upper bits ignored.
    CHECK(dcls.push_pair(0x1234, 0x0034));
    CHECK(dcls.comparisons() == 1 && dcls.mismatch_count() == 0);
    CHECK(!dcls.push_pair(0x55, 0xaa));
    CHECK(dcls.fault_latched());
    CHECK(dcls.first_fault().point_index == 1);
    CHECK(dcls.first_fault().kind == DclsInputKind::InstructionResult);
    CHECK(dcls.first_fault().primary == 0x55 &&
          dcls.first_fault().secondary == 0xaa &&
          dcls.first_fault().xor_value == 0xff);
    CHECK(dcls.mismatch_count() == 1);
    CHECK(dcls.irq() && dcls.reaction_latched());
    CHECK(dcls.active_reaction() == DclsReaction::Irq);
    CHECK(reactions.size() == 1 && reactions[0] == DclsReaction::Irq);
    // Subsequent mismatches count but do not overwrite first fault/reaction.
    CHECK(!dcls.push_pair(1, 2));
    CHECK(dcls.mismatch_count() == 2);
    CHECK(dcls.first_fault().primary == 0x55);
    CHECK(reactions.size() == 1);
    CHECK(dcls.clear_ack());
    CHECK(!dcls.fault_latched() && !dcls.irq() && dcls.mismatch_count() == 0);

    // Reactions + abstraction fault injection.
    const DclsReaction rs[] = { DclsReaction::LogOnly, DclsReaction::Irq,
                                DclsReaction::Isolate,
                                DclsReaction::ResetDomain,
                                DclsReaction::SafeState };
    const DclsInputKind kinds[] = { DclsInputKind::InstructionResult,
                                    DclsInputKind::Bus,
                                    DclsInputKind::Peripheral };
    for (size_t i = 0; i < sizeof(rs) / sizeof(rs[0]); ++i) {
        CHECK(dcls.configure(8, 16, rs[i], &err));
        CHECK(dcls.inject_fault(static_cast<uint32_t>(i), 0x11, 0x22,
                                kinds[i % 3]));
        CHECK(dcls.fault_latched());
        CHECK(dcls.active_reaction() == rs[i]);
        CHECK(dcls.first_fault().kind == kinds[i % 3]);
        CHECK(dcls.first_fault().point_index == static_cast<uint32_t>(i));
        dcls.clear_ack();
    }
    CHECK(!dcls.inject_fault(99, 1, 2));

    // Compare-point bound.
    CHECK(dcls.configure(8, 2, DclsReaction::LogOnly, &err));
    CHECK(dcls.push_pair(1, 1));
    CHECK(dcls.push_pair(2, 2));
    CHECK(!dcls.push_pair(3, 3));
    CHECK(dcls.mismatch_count() == 0);

    // Level 2 real-CPU observation is explicitly gated/unsupported.
    CHECK(!dcls.level2_supported());
    CHECK(dcls.achieved_level() == 1);
    CHECK(!dcls.enable_level2_real_cpu(&err));
    CHECK(err.find("UNSUPPORTED") != std::string::npos);
}

static void test_safety_monitor()
{
    SafetyMonitor mon;
    std::string err;
    CHECK(!mon.register_source(0, ""));
    CHECK(mon.register_source(1, "DCLS_MISMATCH"));
    CHECK(mon.register_source(2, "PVT_TEMP"));
    CHECK(!mon.register_source(1, "DUP"));
    CHECK(mon.has_source(1) && !mon.has_source(99));
    CHECK(!mon.report_event(99, SafetySeverity::Critical, "SAIL", 1, "x", &err));
    CHECK(!mon.configure_policy(99, SafetySeverity::Critical,
                                SafetyReaction::LogOnly, &err));

    std::vector<SafetyEvent> seen;
    mon.on_reaction = [&](const SafetyEvent &ev) { seen.push_back(ev); };
    CHECK(mon.configure_policy(1, SafetySeverity::Critical,
                               SafetyReaction::SubsystemReset, &err));
    CHECK(mon.report_critical(1, "SAIL", 1234, "dcls mismatch", &err));
    CHECK(mon.fault_latched());
    CHECK(!mon.irq()); // non-IRQ reaction
    CHECK(mon.last_reaction() == SafetyReaction::SubsystemReset);
    CHECK(mon.event_count() == 1 && mon.log().size() == 1);
    CHECK(seen.size() == 1 && seen[0].domain == "SAIL" &&
          seen[0].time_ns == 1234 &&
          seen[0].reaction == SafetyReaction::SubsystemReset);

    // Non-target domain event with IRQ reaction latches IRQ separately.
    CHECK(mon.configure_policy(2, SafetySeverity::Warning,
                               SafetyReaction::Irq, &err));
    CHECK(mon.report_event(2, SafetySeverity::Warning, "VDD_NPU", 2345,
                           "warn", &err));
    CHECK(mon.irq() && mon.last_reaction() == SafetyReaction::Irq);
    CHECK(mon.log().size() == 2 && mon.log().back().domain == "VDD_NPU");
    CHECK(mon.ack_clear());
    CHECK(!mon.fault_latched() && !mon.irq());
    CHECK(mon.event_count() == 2); // log/history retained after ack

    // Bounded log/overflow behavior.
    for (uint32_t i = 0; i < SafetyMonitor::kMaxLog + 5; ++i) {
        CHECK(mon.report_event(2, SafetySeverity::Info, "APP", 3000 + i,
                               "info", &err));
    }
    CHECK(mon.log().size() == SafetyMonitor::kMaxLog);
    CHECK(mon.overflow_count() >= 5);
    mon.reset();
    CHECK(mon.log().empty() && mon.event_count() == 0 &&
          mon.overflow_count() == 0);
}

static void test_sram_and_sail()
{
    SafetySram sram(256);
    uint8_t w[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
    uint8_t r[8] = {};
    CHECK(sram.size() == 256);
    CHECK(sram.write(16, w, sizeof w));
    CHECK(sram.read(16, r, sizeof r) && std::memcmp(w, r, sizeof w) == 0);
    CHECK(!sram.write(252, w, sizeof w));
    CHECK(!sram.read(252, r, sizeof w));
    sram.set_retention_preserve(true);
    CHECK(sram.retention_preserve());
    sram.reset();
    CHECK(sram.read(16, r, sizeof r));
    uint8_t zeros[8] = {};
    CHECK(std::memcmp(r, zeros, sizeof r) == 0);

    Mhu mhu;
    PowerController power;
    SafetyMonitor monitor;
    std::string err;
    CHECK(monitor.register_source(10, "SAIL_DCLS"));
    SailSubsystem sail(&mhu, &power, &monitor);
    CHECK(sail.configure_sram(4096, &err));
    CHECK(!sail.configure_sram(0, &err));
    CHECK(!sail.configure_sram(SafetySram::kDefaultBytes + 1, &err));
    CHECK(sail.boot(&err));
    CHECK(sail.powered() && sail.booted());
    CHECK(sail.level2_status() == 0);
    CHECK(std::string(sail.criticality()) == "SAIL_DOMAIN");

    // DCLS reaction integrated with Safety Monitor, only SAIL domain event.
    sail.dcls().on_reaction = [&](const Dcls::FirstFault &,
                                  DclsReaction reaction) {
        monitor.report_critical(10, "SAIL", 777,
                                 to_string(reaction), &err);
    };
    CHECK(!sail.dcls().push_pair(1, 2));
    CHECK(monitor.fault_latched());
    CHECK(monitor.log().size() == 1 && monitor.log()[0].domain == "SAIL");
    CHECK(monitor.log()[0].time_ns == 777);

    // MHU round-trip through Phase 7 MHU.
    CHECK(mhu.send("APP", "SAIL", 0, 0x1234, &err));
    uint32_t v = 0;
    CHECK(mhu.receive("APP", "SAIL", 0, &v, &err) && v == 0x1234);
    CHECK(mhu.send("SAIL", "APP", 1, 0x5678, &err));
    CHECK(mhu.receive("SAIL", "APP", 1, &v, &err) && v == 0x5678);

    // Abstract CAN/Ethernet peer works without Phase 10.
    SailAbstractPeer peer;
    SailAbstractPeer::Frame cf;
    cf.bus = SailAbstractPeer::Bus::Can;
    cf.id = 0x123;
    cf.payload = { 1, 2, 3 };
    CHECK(!peer.send(cf, &err) && err == "PEER_LINK_DOWN");
    CHECK(peer.connect(SailAbstractPeer::Bus::Can));
    CHECK(peer.send(cf, &err));
    CHECK(peer.tx_count(SailAbstractPeer::Bus::Can) == 1);
    SailAbstractPeer::Frame rx;
    CHECK(peer.receive(SailAbstractPeer::Bus::Can, rx, &err));
    CHECK(rx.id == 0x123 && rx.payload == cf.payload);
    CHECK(peer.rx_count(SailAbstractPeer::Bus::Can) == 1);
    CHECK(!peer.receive(SailAbstractPeer::Bus::Can, rx, &err) &&
          err == "PEER_EMPTY");
    SailAbstractPeer::Frame ef;
    ef.bus = SailAbstractPeer::Bus::Ethernet;
    ef.payload = { 9, 9 };
    CHECK(!peer.is_up(SailAbstractPeer::Bus::Ethernet));
    peer.inject_rx(ef);
    CHECK(peer.receive(SailAbstractPeer::Bus::Ethernet, rx, &err));
    CHECK(rx.payload == ef.payload);
    peer.reset();
    CHECK(peer.tx_count(SailAbstractPeer::Bus::Can) == 0);

    // Power gating admission + wake.
    CHECK(sail.power_off(&err));
    CHECK(power.state("VDD_SAIL") == PowerState::Transition);
    CHECK(!power.admit("VDD_SAIL", &err) && err == "POWER_TRANSITION");
    power.advance_ns(100.0);
    CHECK(power.state("VDD_SAIL") == PowerState::Off);
    CHECK(!power.admit("VDD_SAIL", &err) && err == "POWER_OFF");
    CHECK(!sail.boot(&err));
    CHECK(sail.wake(&err));
    power.advance_ns(100.0);
    CHECK(sail.boot(&err));
    CHECK(sail.reset(&err));
    CHECK(!sail.booted());

    // SafetyDmac uses Phase 7 SystemDmac via shared fabric.
    SocAddressMap map;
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
    uint8_t src[8] = { 5, 6, 7, 8, 9, 10, 11, 12 };
    MemoryRequest wr;
    wr.address = 0x80000000ull;
    wr.data = src;
    wr.length = 8;
    wr.attributes.initiator = MemoryInitiator::Dma;
    CHECK(mem.write(wr).ok());
    SafetyDmac sd(&fabric, 4);
    CHECK(sd.configure_transfer(0, 0x80000000u, 0x80000100u, 8, &err));
    CHECK(sd.start_channel(0, &err));
    uint8_t out[8] = {};
    MemoryRequest rd;
    rd.address = 0x80000100ull;
    rd.data = out;
    rd.length = 8;
    rd.attributes.initiator = MemoryInitiator::Dma;
    CHECK(mem.read(rd).ok());
    CHECK(std::memcmp(src, out, 8) == 0);
}

int sc_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    test_dcls();
    test_safety_monitor();
    test_sram_and_sail();
    if (failures) {
        std::fprintf(stderr, "SAIL TESTS FAILED: %d\n", failures);
        return 1;
    }
    std::printf("ALL SAIL TESTS PASSED\n");
    return 0;
}
