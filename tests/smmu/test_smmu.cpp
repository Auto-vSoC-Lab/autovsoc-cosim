#include <systemc>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "interconnect/firewall.h"
#include "smmu/descriptor.h"
#include "smmu/system_mmu.h"
#include "smmu/smmu_registers.h"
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

class WalkerRam : public WalkerMemory {
public:
    std::map<uint64_t, uint8_t> bytes;
    std::vector<std::pair<uint64_t, size_t>> reads;
    bool fail = false;

    void write64(uint64_t addr, uint64_t v)
    {
        for (unsigned i = 0; i < 8; ++i) {
            bytes[addr + i] = static_cast<uint8_t>(v >> (8u * i));
        }
    }
    bool read(uint64_t addr, uint8_t *buf, size_t len) override
    {
        reads.emplace_back(addr, len);
        if (fail) {
            return false;
        }
        for (size_t i = 0; i < len; ++i) {
            auto it = bytes.find(addr + i);
            buf[i] = it == bytes.end() ? 0 : it->second;
        }
        return true;
    }
};

static bool reads_within_aperture(const WalkerRam &ram, uint64_t base,
                                  uint64_t size)
{
    for (const auto &r : ram.reads) {
        if (r.first < base || r.second > size ||
            r.first - base > size - r.second) {
            return false;
        }
    }
    return true;
}

static SmmuContext make_ctx(uint64_t root = 0x10000000ull)
{
    SmmuContext c;
    c.enabled = true;
    c.mode = SmmuMode::Translate;
    c.sec_allowed = 3;
    c.r_perm = true;
    c.w_perm = true;
    c.ttbr = root;
    c.walker_base = 0x10000000ull;
    c.walker_size = 0x4000ull;
    c.input_width = 40;
    c.output_width = 40;
    return c;
}

static void map_page(WalkerRam &ram, uint32_t l2_index, uint64_t leaf)
{
    ram.write64(0x10000000ull + 0 * 8, encode_table_descriptor(0x10002000ull));
    ram.write64(0x10002000ull + 0 * 8, encode_table_descriptor(0x10003000ull));
    ram.write64(0x10003000ull + l2_index * 8ull, leaf);
}

static void map_page_at(WalkerRam &ram, uint64_t base, uint32_t l2_index,
                        uint64_t leaf)
{
    ram.write64(base, encode_table_descriptor(base + 0x2000));
    ram.write64(base + 0x2000, encode_table_descriptor(base + 0x3000));
    ram.write64(base + 0x3000 + l2_index * 8ull, leaf);
}

static DmaAttributes attrs(DmaAccessType access = DmaAccessType::Read,
                           SecurityState sec = SecurityState::NonSecure,
                           PrivilegeLevel priv = PrivilegeLevel::Privileged,
                           uint16_t master = 1, uint16_t stream = 0x10)
{
    DmaAttributes a;
    a.logical_master_id = master;
    a.requester_id = master;
    a.stream_id = stream;
    a.access_type = access;
    a.security = sec;
    a.privilege = priv;
    return a;
}

static void test_descriptors_and_context()
{
    uint64_t next = 0;
    CHECK(decode_table_descriptor(encode_table_descriptor(0x10002000ull), next));
    CHECK(next == 0x10002000ull);
    CHECK(!decode_table_descriptor(1ull, next));
    CHECK(!decode_table_descriptor(encode_table_descriptor(0x10002000ull) |
                                   (1ull << 2), next));

    SmmuLeaf leaf;
    uint64_t raw = encode_leaf_descriptor(0x80000000ull, true, true, true,
                                          true, false);
    CHECK(decode_leaf_descriptor(raw, leaf));
    CHECK(leaf.pa_page == 0x80000000ull && leaf.r && leaf.w && leaf.user &&
          leaf.secure && !leaf.non_secure);
    CHECK(!decode_leaf_descriptor(raw | (1ull << 7), leaf));  // reserved
    CHECK(!decode_leaf_descriptor(
        encode_leaf_descriptor(0x80000000ull, false, true, true, true, true),
        leaf));  // W without R

    SmmuContext c = make_ctx();
    std::string err;
    CHECK(validate_context(c, &err));
    c.ttbr = 0x10001000ull;
    CHECK(!validate_context(c, &err));
    c = make_ctx();
    c.walker_size = 0;
    CHECK(!validate_context(c, &err));
    // Full 8 KiB L0 table must fit in the walker window.
    c = make_ctx();
    c.walker_size = 0x1000ull;  // 4 KiB window
    CHECK(!validate_context(c, &err));
    SystemMmu mmu;
    CHECK(!mmu.configure_stream(0x10, c, &err));
    c = make_ctx();
    c.walker_size = 0x5000ull;
    c.ttbr = c.walker_base + 0x4000ull;  // only 4 KiB remains for L0
    CHECK(!validate_context(c, &err));
    WalkerRam ram;
    PageTableWalker walker(&ram);
    uint64_t pa = 0;
    FaultReason reason = FaultReason::None;
    c = make_ctx();
    c.walker_size = 0x1000ull;
    CHECK(!walker.walk(c, 0x10, 0x2000, attrs(), pa, reason));
    CHECK(reason == FaultReason::DescriptorInvalid);
    CHECK(ram.reads.empty());
    c = make_ctx();
    c.input_width = 20;
    CHECK(!validate_context(c, &err));
}

static void test_translation_and_faults()
{
    WalkerRam ram;
    // IOVA 0x2000: L0[0], L1[0], L2[2] leaf -> PA page 0x80000000.
    map_page(ram, 2, encode_leaf_descriptor(0x80000000ull, true, true, true,
                                            true, true));
    SystemMmu mmu;
    mmu.set_walker_memory(&ram);
    CHECK(mmu.configure_stream(0x10, make_ctx()));

    uint64_t pa = 0;
    FaultReason reason;
    CHECK(mmu.translate_addr(0x10, 0x2000, 4,
                             attrs(DmaAccessType::Write), pa, reason));
    CHECK(pa == 0x80000000ull);
    CHECK(mmu.page_walks() == 1);
    CHECK(reads_within_aperture(ram, 0x10000000ull, 0x4000ull));
    // TLB hit.
    CHECK(mmu.translate_addr(0x10, 0x2000, 4,
                             attrs(DmaAccessType::Write), pa, reason));
    CHECK(mmu.page_walks() == 1);
    CHECK(mmu.tlb().hits() >= 1);

    // Change leaf PA; without invalidation TLB still returns old mapping.
    map_page(ram, 2, encode_leaf_descriptor(0x81000000ull, true, true, true,
                                            true, true));
    CHECK(mmu.translate_addr(0x10, 0x2000, 4, attrs(), pa, reason));
    CHECK(pa == 0x80000000ull);

    // CONTEXT invalidation bumps generation and forces walk to new PA.
    std::string err;
    CHECK(mmu.invalidate_context(0x10, &err));
    CHECK(mmu.streams().generation(0x10) == 2);
    CHECK(mmu.translate_addr(0x10, 0x2000, 4, attrs(), pa, reason));
    CHECK(pa == 0x81000000ull);
    CHECK(mmu.page_walks() == 2);

    // RANGE invalidation removes matching entries without generation bump.
    uint32_t gen_before = mmu.streams().generation(0x10);
    CHECK(mmu.invalidate_range(0x10, 0x2000, 1, &err));
    CHECK(mmu.streams().generation(0x10) == gen_before);
    CHECK(!mmu.invalidate_range(0x10, 0x2000, 0, &err));
    CHECK(!mmu.invalidate_range(0x10, 0xfffff00000ull, 1048576, &err));
    CHECK(!mmu.invalidate_range(0x99, 0, 1, &err));

    // Permission matrix: leaf read-only rejects write even if context allows.
    WalkerRam ram2;
    map_page(ram2, 2, encode_leaf_descriptor(0x80000000ull, true, false, false,
                                             true, true));
    SystemMmu mmu2;
    mmu2.set_walker_memory(&ram2);
    CHECK(mmu2.configure_stream(0x10, make_ctx()));
    CHECK(mmu2.translate_addr(0x10, 0x2000, 4, attrs(), pa, reason));
    CHECK(mmu2.translate_addr(0x10, 0x2000, 4,
                              attrs(DmaAccessType::Write), pa, reason) == false);
    CHECK(reason == FaultReason::PermissionDenied);
    // User privilege denied when leaf U=0.
    CHECK(!mmu2.translate_addr(0x10, 0x2000, 4,
                               attrs(DmaAccessType::Read,
                                     SecurityState::NonSecure,
                                     PrivilegeLevel::User), pa, reason));
    CHECK(reason == FaultReason::PermissionDenied);

    // BYPASS / ABORT / unknown / disabled behavior.
    SystemMmu mmu3;
    SmmuContext bypass = make_ctx();
    bypass.mode = SmmuMode::Bypass;
    bypass.sec_allowed = 2;  // non-secure only for security-deny test
    CHECK(mmu3.configure_stream(0x11, bypass));
    CHECK(mmu3.translate_addr(0x11, 0x12340000ull, 8, attrs(), pa, reason));
    CHECK(pa == 0x12340000ull);
    CHECK(!mmu3.translate_addr(0x11, 0x12340000ull, 8,
                               attrs(DmaAccessType::Read, SecurityState::Secure),
                               pa, reason));
    CHECK(reason == FaultReason::PermissionDenied);
    SmmuContext abort_ctx = make_ctx();
    abort_ctx.mode = SmmuMode::Abort;
    CHECK(mmu3.configure_stream(0x12, abort_ctx));
    CHECK(!mmu3.translate_addr(0x12, 0, 4, attrs(), pa, reason));
    CHECK(reason == FaultReason::StreamDisabled);
    CHECK(!mmu3.translate_addr(0x13, 0, 4, attrs(), pa, reason));
    CHECK(reason == FaultReason::UnmappedStream);
    mmu3.set_enabled(false);
    CHECK(!mmu3.translate_addr(0x11, 0, 4, attrs(), pa, reason));
    CHECK(reason == FaultReason::SmmuDisabled);

    // Walker range failure.
    WalkerRam ram3;
    map_page(ram3, 2, encode_leaf_descriptor(0x80000000ull, true, true, true,
                                             true, true));
    SystemMmu mmu4;
    mmu4.set_walker_memory(&ram3);
    SmmuContext small = make_ctx();
    small.walker_size = 0x2000;  // L1/L2 outside window -> walker range fault
    CHECK(mmu4.configure_stream(0x10, small, &err));
    CHECK(!mmu4.translate_addr(0x10, 0x2000, 4, attrs(), pa, reason));
    CHECK(reason == FaultReason::WalkerRange);
    CHECK(ram3.reads.size() == 1);
    CHECK(reads_within_aperture(ram3, small.walker_base, small.walker_size));
}

static void test_fault_snapshot_lifecycle()
{
    SystemMmu mmu;
    mmu.set_enabled(false);
    uint64_t pa = 0;
    FaultReason reason;
    DmaAttributes a1 = attrs(DmaAccessType::Read, SecurityState::NonSecure,
                             PrivilegeLevel::Privileged, 1, 0x10);
    DmaAttributes a2 = attrs(DmaAccessType::Write, SecurityState::NonSecure,
                             PrivilegeLevel::Privileged, 2, 0x11);
    DmaAttributes a3 = attrs(DmaAccessType::Read, SecurityState::NonSecure,
                             PrivilegeLevel::Privileged, 3, 0x12);
    CHECK(!mmu.translate_addr(0x10, 0x1000, 4, a1, pa, reason));
    CHECK(mmu.faults().first_fault_latched());
    CHECK(mmu.faults().global_record().logical_master_id == 1);
    CHECK(!mmu.translate_addr(0x11, 0x2000, 4, a2, pa, reason));
    CHECK(mmu.faults().late_count() == 1);
    FaultSnapshot snap0 = mmu.faults().snapshot(10);
    CHECK(snap0.valid && snap0.record.logical_master_id == 1 &&
          snap0.record.reason == FaultReason::SmmuDisabled);
    FaultSnapshot snap1 = mmu.faults().snapshot(11);
    CHECK(snap1.valid && snap1.epoch == 1 && snap1.record.logical_master_id == 1);

    // W1C clears global latch/overflow but preserves active snapshots.
    mmu.faults().w1c_global();
    CHECK(!mmu.faults().first_fault_latched());
    CHECK(snap0.valid);
    CHECK(mmu.faults().snapshot(12).record.logical_master_id == 0);

    // New fault after W1C latches a new global record; old snapshot intact.
    CHECK(!mmu.translate_addr(0x12, 0x3000, 4, a3, pa, reason));
    CHECK(mmu.faults().global_record().logical_master_id == 3);
    FaultSnapshot still0 = mmu.faults().snapshot(10);
    CHECK(still0.epoch == 1 && still0.record.logical_master_id == 1);
    CHECK(mmu.faults().release(10));
    FaultSnapshot fresh0 = mmu.faults().snapshot(10);
    CHECK(fresh0.epoch == 2 && fresh0.record.logical_master_id == 3);
    CHECK(!mmu.faults().release(99));
    mmu.faults().reset();
    CHECK(!mmu.faults().first_fault_latched());
}

static void test_fault_snapshot_register_stability()
{
    SystemMmu mmu;
    SmmuRegisters regs(&mmu);
    uint64_t pa = 0;
    FaultReason reason = FaultReason::None;
    DmaAttributes a = attrs(DmaAccessType::Write, SecurityState::NonSecure,
                            PrivilegeLevel::Privileged, 7, 0x10);
    // Reading fault registers before any fault must not lock an empty snapshot.
    CHECK(regs.read_reg_req(0x040, 1) == 0u);
    CHECK(regs.read_reg_req(0x048, 1) == 0u);
    CHECK((regs.read_reg_req(0x070, 1) & (1u << 16)) == 0u);
    CHECK(!mmu.translate_addr_for_requester(0x10, 0x12345000ull, 4, a, 7,
                                            pa, reason));
    CHECK(mmu.faults().first_fault_latched());

    // Requester A captures the first fault via FAULT_STATUS.
    uint32_t fs = regs.read_reg_req(0x040, 1);
    CHECK((fs & 1u) != 0);
    uint32_t info = regs.read_reg_req(0x048, 1);
    CHECK((info & 0xfu) == static_cast<uint32_t>(FaultReason::SmmuDisabled));
    CHECK(((info >> 4) & 3u) == 1u);
    uint32_t iova_lo = regs.read_reg_req(0x050, 1);
    uint32_t iova_hi = regs.read_reg_req(0x054, 1);
    CHECK((((uint64_t)iova_hi << 32) | iova_lo) == 0x12345000ull);
    uint32_t dev = regs.read_reg_req(0x060, 1);
    CHECK((dev & 0xffffu) == 0x10u);
    CHECK(((dev >> 16) & 0xffffu) == 7u);
    uint32_t snap = regs.read_reg_req(0x070, 1);
    CHECK((snap & (1u << 16)) != 0);
    uint16_t epoch1 = static_cast<uint16_t>(snap & 0xffffu);
    CHECK(epoch1 != 0);

    // Repeated reads preserve the snapshot and epoch.
    CHECK(regs.read_reg_req(0x048, 1) == info);
    CHECK(regs.read_reg_req(0x050, 1) == iova_lo);
    CHECK(static_cast<uint16_t>(regs.read_reg_req(0x070, 1) & 0xffffu) ==
          epoch1);

    // Requester B (ID 2) clears the global latch; A's snapshot stays stable.
    regs.write_reg_req(0x040, 1, 2);
    CHECK(!mmu.faults().first_fault_latched());
    CHECK(regs.read_reg_req(0x048, 1) == info);
    CHECK(regs.read_reg_req(0x050, 1) == iova_lo);
    CHECK(regs.read_reg_req(0x054, 1) == iova_hi);
    CHECK(regs.read_reg_req(0x058, 1) == 0u);
    CHECK(regs.read_reg_req(0x060, 1) == dev);
    CHECK(static_cast<uint16_t>(regs.read_reg_req(0x070, 1) & 0xffffu) ==
          epoch1);

    // Requester B triggers a distinct fault B and captures it as ID 2.
    DmaAttributes b = attrs(DmaAccessType::Read, SecurityState::NonSecure,
                            PrivilegeLevel::Privileged, 8, 0x11);
    CHECK(!mmu.translate_addr_for_requester(0x11, 0x99999000ull, 4, b, 2,
                                            pa, reason));
    CHECK(mmu.faults().global_record().iova == 0x99999000ull);
    uint32_t b_info = regs.read_reg_req(0x048, 2);
    CHECK((b_info & 0xfu) == static_cast<uint32_t>(FaultReason::SmmuDisabled));
    CHECK(((b_info >> 4) & 3u) == 0u);
    uint32_t b_iova_lo = regs.read_reg_req(0x050, 2);
    uint32_t b_iova_hi = regs.read_reg_req(0x054, 2);
    CHECK((((uint64_t)b_iova_hi << 32) | b_iova_lo) == 0x99999000ull);
    uint32_t b_dev = regs.read_reg_req(0x060, 2);
    CHECK((b_dev & 0xffffu) == 0x11u);
    CHECK(((b_dev >> 16) & 0xffffu) == 8u);

    // Fault B did not overwrite A's snapshot.
    CHECK(regs.read_reg_req(0x048, 1) == info);
    uint32_t still_lo = regs.read_reg_req(0x050, 1);
    uint32_t still_hi = regs.read_reg_req(0x054, 1);
    CHECK((((uint64_t)still_hi << 32) | still_lo) == 0x12345000ull);

    // Release allows A to capture the current global fault B.
    regs.write_reg_req(0x078, 1, 1);
    CHECK((regs.read_reg_req(0x070, 1) & (1u << 16)) == 0);
    CHECK((regs.read_reg_req(0x040, 1) & 1u) != 0);
    CHECK(regs.read_reg_req(0x048, 1) == b_info);
    uint32_t iova2_lo = regs.read_reg_req(0x050, 1);
    uint32_t iova2_hi = regs.read_reg_req(0x054, 1);
    CHECK((((uint64_t)iova2_hi << 32) | iova2_lo) == 0x99999000ull);
    CHECK(regs.read_reg_req(0x060, 1) == b_dev);
    uint32_t snap2 = regs.read_reg_req(0x070, 1);
    CHECK((snap2 & (1u << 16)) != 0);
    CHECK(static_cast<uint16_t>(snap2 & 0xffffu) ==
          static_cast<uint16_t>(epoch1 + 1));
}

static void test_firewall_and_fabric_integration()
{
    SocAddressMap map;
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
    dram.backend_addr_limit = 1ull << 32;
    CHECK(map.add_region(dram, &err));

    SparseMemory mem_target(0x80000000ull, 0x10000ull);
    MemoryService mem(&map);
    CHECK(mem.attach_target("dram", &mem_target, &err));

    WalkerRam ram;
    map_page(ram, 2, encode_leaf_descriptor(0x80000000ull, true, true, true,
                                            true, true));
    SystemMmu mmu;
    mmu.set_walker_memory(&ram);
    CHECK(mmu.configure_stream(0x10, make_ctx()));

    Firewall firewall;
    firewall.add_allowed_iova(5, 0x2000, 0x1000);
    Firewall::RegionPolicy rp;
    rp.allow_read = true;
    rp.allow_write = true;
    rp.secure_only = false;
    firewall.set_region_policy("dram", rp);

    DmaFabric fabric(map, mem);
    fabric.set_firewall_hook(&firewall);
    fabric.set_smmu_hook(&mmu);
    fabric.set_post_translation_policy(&firewall);
    DmaPayloadHandle payload = std::make_shared<DmaPayload>(16, 0x5c);
    DmaRequest req;
    req.address = 0x2000;
    req.command = DmaCommand::Write;
    req.payload = payload;
    req.length = 16;
    req.attributes = attrs(DmaAccessType::Write, SecurityState::NonSecure,
                           PrivilegeLevel::Privileged, 5, 0x10);
    DmaFabricResult res = fabric.submit(req);
    CHECK(res.ok());
    CHECK(res.bytes_completed == 16);

    std::vector<uint8_t> got(16, 0);
    MemoryRequest mr;
    mr.address = 0x80000000ull;
    mr.data = got.data();
    mr.length = 16;
    mr.attributes.initiator = MemoryInitiator::Dma;
    CHECK(mem.read(mr).ok());
    for (uint8_t b : got) {
        CHECK(b == 0x5c);
    }

    // Pre-translation firewall IOVA range denial.
    DmaRequest outside = req;
    outside.address = 0x3000;
    CHECK(fabric.submit(outside).error == DmaError::ConfigError);

    // Post-translation physical region policy denial.
    rp.secure_only = true;
    firewall.set_region_policy("dram", rp);
    CHECK(fabric.submit(req).error == DmaError::ConfigError);
}

static void test_fabric_access_type_sync()
{
    SocAddressMap map;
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
    dram.backend_addr_limit = 1ull << 32;
    CHECK(map.add_region(dram, &err));

    SparseMemory mem_target(0x80000000ull, 0x10000ull);
    MemoryService mem(&map);
    CHECK(mem.attach_target("dram", &mem_target, &err));

    WalkerRam ram;
    map_page(ram, 2, encode_leaf_descriptor(0x80000000ull, true, false, true,
                                            true, true));
    SystemMmu mmu;
    mmu.set_walker_memory(&ram);
    CHECK(mmu.configure_stream(0x10, make_ctx()));

    DmaFabric fabric(map, mem);
    fabric.set_smmu_hook(&mmu);

    std::vector<uint8_t> sentinel(16, 0xa5);
    MemoryRequest init;
    init.address = 0x80000000ull;
    init.data = sentinel.data();
    init.length = sentinel.size();
    init.attributes.initiator = MemoryInitiator::Dma;
    CHECK(mem.write(init).ok());

    // Write command with default/Read attribute must be denied by read-only
    // leaf after DmaFabric syncs effective access_type from command.
    DmaPayloadHandle payload = std::make_shared<DmaPayload>(16, 0x5c);
    DmaRequest req;
    req.address = 0x2000;
    req.command = DmaCommand::Write;
    req.payload = payload;
    req.length = 16;
    req.attributes = attrs(DmaAccessType::Read, SecurityState::NonSecure,
                           PrivilegeLevel::Privileged, 5, 0x10);
    DmaFabricResult res = fabric.submit(req);
    CHECK(!res.ok());
    CHECK(res.error == DmaError::ConfigError);
    CHECK(res.bytes_completed == 0);
    CHECK(mmu.faults().global_record().reason ==
          FaultReason::PermissionDenied);

    std::vector<uint8_t> got(16, 0);
    MemoryRequest mr;
    mr.address = 0x80000000ull;
    mr.data = got.data();
    mr.length = 16;
    mr.attributes.initiator = MemoryInitiator::Dma;
    CHECK(mem.read(mr).ok());
    for (uint8_t b : got) {
        CHECK(b == 0xa5);
    }
}

static void test_guest_mmio_registers()
{
    WalkerRam ram;
    const uint64_t table_base = 0x81000000ull;
    const uint64_t strtab_base = 0x82000000ull;
    const uint16_t stream = 0x10;
    map_page_at(ram, table_base, 2,
                encode_leaf_descriptor(0x80000000ull, true, true, true,
                                       true, true));
    uint64_t rec = strtab_base + (uint64_t)stream * 64ull;
    ram.write64(rec + 0x00, 0xf5ull);
    ram.write64(rec + 0x08, table_base);
    ram.write64(rec + 0x10, table_base);
    ram.write64(rec + 0x18, 0x4000ull);
    ram.write64(rec + 0x20, 0ull);

    SystemMmu mmu;
    mmu.set_walker_memory(&ram);
    SmmuRegisters regs(&mmu);
    auto rd = [&](uint32_t off, uint16_t rid) {
        return regs.read_reg_req(off, rid);
    };
    auto wr = [&](uint32_t off, uint32_t v, uint16_t rid) {
        regs.write_reg_req(off, v, rid);
    };
    auto wr64 = [&](uint32_t off, uint64_t v, uint16_t rid) {
        wr(off, (uint32_t)v, rid);
        wr(off + 4, (uint32_t)(v >> 32), rid);
    };
    auto poll = [&](uint16_t rid) {
        uint32_t st;
        unsigned guard = 0;
        do {
            st = rd(0x30, rid);
        } while ((st & 1u) && ++guard < 8);
        return st;
    };

    wr(0x000, 1, 1);
    wr64(0x008, strtab_base, 1);
    wr(0x010, 64 * 256, 1);
    wr(0x018, ((uint32_t)stream << 16) | 2u, 1);
    wr(0x01c, 0, 1);
    uint32_t st = poll(1);
    CHECK((st & 3u) == 0);

    uint64_t pa = 0;
    FaultReason reason = FaultReason::None;
    DmaAttributes a = attrs(DmaAccessType::Write, SecurityState::NonSecure,
                            PrivilegeLevel::Privileged, 1, stream);
    CHECK(mmu.translate_addr_for_requester(stream, 0x2000, 4, a, 1, pa,
                                           reason));
    CHECK(pa == 0x80000000ull);

    map_page_at(ram, table_base, 2,
                encode_leaf_descriptor(0x80100000ull, true, true, true,
                                       true, true));
    CHECK(mmu.translate_addr_for_requester(stream, 0x2000, 4, a, 1, pa,
                                           reason));
    CHECK(pa == 0x80000000ull);
    wr64(0x020, 0x2000ull, 1);
    wr(0x028, 1, 1);
    wr(0x018, ((uint32_t)stream << 16) | 3u, 1);
    wr(0x01c, 0, 1);
    st = poll(1);
    CHECK((st & 3u) == 0);
    CHECK(mmu.translate_addr_for_requester(stream, 0x2000, 4, a, 1, pa,
                                           reason));
    CHECK(pa == 0x80100000ull);

    wr(0x018, ((uint32_t)stream << 16) | 2u, 1);
    wr(0x01c, 0, 2);
    uint32_t st2 = rd(0x30, 2);
    CHECK((st2 & 2u) != 0);
    CHECK(((st2 >> 8) & 0xfu) == 8u);
    wr(0x01c, 0, 1);
    st = poll(1);
    CHECK((st & 3u) == 0);

    wr(0x000, 0, 1);
    CHECK(!mmu.translate_addr_for_requester(stream, 0x2000, 4, a, 1, pa,
                                            reason));
    CHECK(reason == FaultReason::SmmuDisabled);
    uint32_t fs = rd(0x040, 1);
    CHECK((fs & 1u) != 0);
    uint32_t info = rd(0x048, 1);
    CHECK((info & 0xfu) == 1u);
    uint32_t iova_lo = rd(0x050, 1);
    uint32_t iova_hi = rd(0x054, 1);
    CHECK((((uint64_t)iova_hi << 32) | iova_lo) == 0x2000ull);
    uint32_t snap = rd(0x070, 1);
    CHECK((snap & (1u << 16)) != 0);
    wr(0x040, 1, 2);
    CHECK(!mmu.faults().first_fault_latched());
    CHECK(!mmu.translate_addr_for_requester(stream, 0x3000, 4, a, 1, pa,
                                            reason));
    uint32_t iova2_lo = rd(0x050, 1);
    CHECK(iova2_lo == 0x2000u);
    wr(0x078, 1, 1);
    CHECK((rd(0x070, 1) & (1u << 16)) == 0);
    CHECK(rd(0x050, 1) == 0x3000u);
    CHECK(rd(0x054, 1) == 0);
}

int sc_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    test_descriptors_and_context();
    test_translation_and_faults();
    test_fault_snapshot_lifecycle();
    test_fault_snapshot_register_stability();
    test_firewall_and_fabric_integration();
    test_fabric_access_type_sync();
    test_guest_mmio_registers();
    if (failures) {
        std::fprintf(stderr, "SMMU TESTS FAILED: %d\n", failures);
        return 1;
    }
    std::printf("ALL SMMU TESTS PASSED\n");
    return 0;
}
