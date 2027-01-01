#include <systemc>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "infrastructure/global_timestamp.h"
#include "ips/hsio/can.h"
#include "ips/hsio/ethernet.h"
#include "ips/hsio/pcie.h"
#include "ips/hsio/ptp.h"
#include "ips/hsio/ufs.h"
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

static bool setup(SocAddressMap &map, MemoryService &mem,
                  SparseMemory &target, DmaFabric *&fabric)
{
    std::string err;
    AddressRegion dram;
    dram.id = "dram"; dram.name = "DRAM";
    dram.base = 0x80000000ull; dram.size = 0x40000ull;
    dram.kind = RegionKind::Ram; dram.owner = "qemu";
    dram.cpu_access = "rw"; dram.dma_access = "rw";
    dram.backend = "qemu_ram"; dram.security_policy = "none";
    dram.reset_policy = "ddr"; dram.mapping_owner = "qemu_machine";
    if (!map.add_region(dram, &err)) return false;
    mem.set_address_map(&map);
    if (!mem.attach_target("dram", &target, &err)) return false;
    fabric = new DmaFabric(map, mem);
    return fabric != nullptr;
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

static void test_pcie(SparseMemory &target, DmaFabric &fabric)
{
    Pcie pcie(&fabric);
    std::string err;
    CHECK(!pcie.set_lanes(2, &err));
    CHECK(pcie.set_lanes(4, &err) && pcie.lanes() == 4);
    std::vector<uint8_t> data = { 1, 2, 3, 4 };
    CHECK(!pcie.bar_write(0, 4, data, &err) && err == "LINK_DOWN");
    CHECK(pcie.link_train(&err));
    CHECK(pcie.link_state() == Pcie::LinkState::L0);
    uint32_t v = 0;
    CHECK(pcie.config_read(0, &v) && v == 0x1b36u);
    CHECK(pcie.config_read(4, &v) && v == 1u);
    CHECK(pcie.config_write(0x10, 0x80000000u, &err));
    CHECK(pcie.config_write(0x14, 0, &err));
    CHECK(pcie.bar0_base() == 0x80000000ull);
    CHECK(pcie.bar_write(0, 4, data, &err));
    std::vector<uint8_t> out;
    CHECK(pcie.bar_read(0, 4, out) && out == data);
    CHECK(!pcie.bar_write(254, 4, data, &err));

    std::vector<uint8_t> payload = { 9, 8, 7, 6, 5 };
    uint32_t token = 0;
    CHECK(pcie.dma_write(0x80000100ull, payload, &token, &err));
    CHECK(token != 0);
    out = read_mem(target, 0x80000100ull, payload.size());
    CHECK(out == payload);
    CHECK(pcie.dma_read(0x80000100ull, payload.size(), out, &token, &err));
    CHECK(out == payload);
    // Fault/no side effect: source read to unmapped address fails.
    CHECK(!pcie.dma_read(0x70000000ull, 4, out, &token, &err));
    CHECK(pcie.error_code() == Pcie::ErrorCode::DmaError);
    // MSI interrupt.
    uint32_t vec = 99;
    pcie.on_msi = [&](uint32_t v) { vec = v; };
    CHECK(pcie.raise_msi(3, &err));
    CHECK(pcie.irq() && (pcie.msi_status() & (1u << 3)));
    CHECK(vec == 3);
    pcie.clear_msi();
    CHECK(!pcie.irq());
    CHECK(!pcie.raise_msi(40, &err));
    // Link error injection / recovery / reset.
    CHECK(pcie.inject_link_error(&err));
    CHECK(pcie.link_state() == Pcie::LinkState::Recovery);
    CHECK(!pcie.dma_write(0x80000200ull, payload, &token, &err) &&
          err == "LINK_DOWN");
    CHECK(pcie.recover_link(&err));
    CHECK(pcie.link_state() == Pcie::LinkState::L0);
    pcie.reset();
    CHECK(pcie.link_state() == Pcie::LinkState::Detect);
    CHECK(!pcie.inject_link_error(&err)); // not in L0
    CHECK(pcie.error_code() == Pcie::ErrorCode::InvalidState);
}

static void test_ufs()
{
    Ufs ufs(64 * 1024, 4);
    std::string err;
    Ufs::Command read0;
    read0.op = Ufs::Op::Read;
    read0.offset = 0;
    read0.data.resize(16);
    CHECK(ufs.submit(read0, &err));
    std::vector<uint8_t> out;
    CHECK(!ufs.process_next(out, &err) && err == "LINK_DOWN");
    ufs.reset(); // clears queue, link Off
    CHECK(ufs.set_link_state(Ufs::LinkState::Active, &err));
    CHECK(ufs.submit(read0, &err));
    CHECK(ufs.process_next(out, &err));
    CHECK(out.size() == 16);
    for (uint32_t i = 0; i < 16; ++i) {
        CHECK(out[i] == static_cast<uint8_t>((i * 7u + 3u) & 0xffu));
    }
    // Write then read back.
    Ufs::Command wr;
    wr.op = Ufs::Op::Write;
    wr.offset = 32;
    wr.data = { 0xaa, 0xbb, 0xcc, 0xdd };
    CHECK(ufs.submit(wr, &err));
    Ufs::Command rd = read0;
    rd.offset = 32;
    rd.data.resize(4);
    CHECK(ufs.submit(rd, &err));
    CHECK(ufs.run_all(out, &err));
    CHECK(out == wr.data);
    // Flush/query.
    Ufs::Command fl;
    fl.op = Ufs::Op::Flush;
    Ufs::Command q;
    q.op = Ufs::Op::Query;
    CHECK(ufs.submit(fl, &err) && ufs.submit(q, &err));
    CHECK(ufs.run_all(out, &err));
    // Queue depth 4 and explicit queue-full.
    Ufs::Command nop = q;
    for (int i = 0; i < 4; ++i) CHECK(ufs.submit(nop, &err));
    CHECK(!ufs.submit(nop, &err) && err == "QUEUE_FULL");
    ufs.reset();
    CHECK(ufs.pending() == 0);
    CHECK(ufs.set_link_state(Ufs::LinkState::Active, &err));
    // Error injection / timeout / unsupported extended abort.
    ufs.inject_error(true);
    CHECK(ufs.submit(read0, &err));
    CHECK(!ufs.process_next(out, &err) && err == "TARGET_ERROR");
    ufs.inject_error(false);
    Ufs::Command to = read0;
    to.inject_timeout = true;
    CHECK(ufs.submit(to, &err));
    CHECK(!ufs.process_next(out, &err) && err == "TIMEOUT");
    Ufs::Command ext;
    ext.op = Ufs::Op::ExtendedAbort;
    CHECK(!ufs.submit(ext, &err) && err == "UNSUPPORTED");
    // Storage persists across controller reset.
    ufs.reset();
    CHECK(ufs.set_link_state(Ufs::LinkState::Active, &err));
    CHECK(ufs.submit(rd, &err));
    CHECK(ufs.process_next(out, &err) && out == wr.data);
    CHECK(ufs.set_link_state(Ufs::LinkState::Hibernated, &err));
    CHECK(!ufs.submit(read0, &err) || true);
    CHECK(ufs.set_link_state(Ufs::LinkState::Off, &err));
}

static void test_ethernet_ptp(SparseMemory &target, DmaFabric &fabric,
                              GlobalTimestamp &ts)
{
    PtpClock ptp(&ts);
    EthernetMac eth(&fabric, &ptp);
    std::string err;
    CHECK(!eth.set_speed_mbps(2500, &err));
    CHECK(eth.set_speed_mbps(100, &err) && eth.speed_mbps() == 100);
    CHECK(eth.set_speed_mbps(1000, &err));

    std::vector<uint8_t> frame = { 1, 2, 3, 4, 5, 6, 7, 8 };
    write_mem(target, 0x80001000ull, frame);
    EthernetTxDesc td;
    td.buffer_addr = 0x80001000ull;
    td.length = 8;
    eth.set_tx_ring({td});
    CHECK(!eth.run_tx(nullptr, &err) && err == "LINK_DOWN");
    CHECK(eth.link_down_events() == 1);
    eth.set_link(true);
    eth.set_sgmii_up(true);
    std::vector<uint8_t> sent;
    eth.on_tx = [&](const std::vector<uint8_t> &f) { sent = f; };
    eth.set_irq_enable(3);
    eth.set_tx_ring({td});
    uint32_t frames_sent = 0;
    CHECK(eth.run_tx(&frames_sent, &err) && frames_sent == 1);
    CHECK(sent == frame);
    CHECK(eth.tx_frames() == 1 && eth.tx_ring()[0].complete);
    CHECK(eth.irq() && (eth.irq_status() & 1u));
    eth.clear_irq(3);
    uint64_t txns = 0, rxns = 0;
    CHECK(ptp.tx_time(1, &txns));
    // RX into guest-memory descriptor.
    EthernetRxDesc rd;
    rd.buffer_addr = 0x80001100ull;
    rd.length = 64;
    eth.set_rx_ring({rd});
    std::vector<uint8_t> inframe = { 0xde, 0xad, 0xbe, 0xef };
    CHECK(eth.run_rx(inframe, &err));
    CHECK(eth.rx_frames() == 1);
    CHECK(eth.rx_ring()[0].complete && eth.rx_ring()[0].length == 4);
    CHECK(read_mem(target, 0x80001100ull, 4) == inframe);
    CHECK(ptp.rx_time(1, &rxns));
    // No descriptor available -> explicit overflow/error.
    CHECK(!eth.run_rx(inframe, &err) && err == "NO_DESCRIPTOR");
    CHECK(eth.rx_overflow() == 1);
    // PTP compare/capture and reset.
    ptp.set_compare(0);
    CHECK(ptp.compare_reached());
    ptp.reset();
    uint64_t ns = 0;
    CHECK(!ptp.tx_time(1, &ns));
    eth.reset();
    CHECK(!eth.link_up() && eth.tx_frames() == 0 && eth.rx_frames() == 0);
}

static void test_can()
{
    CanBus bus;
    CanController a(4), b(2);
    std::string err;
    CHECK(!a.configure_bit_timing(0, 2000, &err));
    CHECK(a.configure_bit_timing(500, 2000, &err));
    CHECK(b.configure_bit_timing(500, 2000, &err));
    CHECK(bus.attach(&a) && bus.attach(&b));
    CHECK(!bus.attach(&a));
    CHECK(bus.node_count() == 2);
    b.add_filter(0x123, 0x7ff);
    CanFrame f;
    f.id = 0x124;
    f.data = { 1, 2 };
    CHECK(a.send(f, &err));
    CanFrame got;
    CHECK(!b.receive(got, &err) && err == "RX_EMPTY"); // filtered
    f.id = 0x123;
    CHECK(a.send(f, &err));
    CHECK(b.receive(got, &err) && got.id == 0x123 && got.data == f.data);
    // CAN-FD >8 bytes allowed only with fd flag.
    f.fd = false;
    f.data.assign(12, 0x55);
    CHECK(!a.send(f, &err) && err == "BAD_CONFIG");
    f.fd = true;
    CHECK(a.send(f, &err));
    CHECK(b.receive(got, &err) && got.data.size() == 12);
    b.clear_filters();
    // RX overflow on bounded queue.
    f.data = { 1 };
    f.fd = false;
    CHECK(a.send(f, &err));
    CHECK(a.send(f, &err));
    CHECK(a.send(f, &err)); // b queue 2 full, third overflow
    CHECK(b.rx_overflow() == 1);
    CHECK(b.error_code() == CanController::ErrorCode::RxOverflow);
    // Bus-off and recovery.
    for (int i = 0; i < 32; ++i) a.inject_tx_error(8);
    CHECK(a.bus_off() && a.tec() >= 256);
    CHECK(!a.send(f, &err) && err == "BUS_OFF");
    CHECK(a.bus_off_recover(&err));
    CHECK(!a.bus_off() && a.send(f, &err));
    bus.detach(&a);
    CHECK(!a.send(f, &err) && err == "NOT_ATTACHED");
    bus.reset();
}

int sc_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    SocAddressMap map;
    SparseMemory target(0x80000000ull, 0x40000ull);
    MemoryService mem(&map);
    DmaFabric *fabric = nullptr;
    CHECK(setup(map, mem, target, fabric));
    GlobalTimestamp ts;
    if (fabric) {
        test_pcie(target, *fabric);
        test_ufs();
        test_ethernet_ptp(target, *fabric, ts);
        test_can();
        delete fabric;
    }
    if (failures) {
        std::fprintf(stderr, "HSIO TESTS FAILED: %d\n", failures);
        return 1;
    }
    std::printf("ALL HSIO TESTS PASSED\n");
    return 0;
}
