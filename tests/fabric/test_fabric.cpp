#include <systemc>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "interconnect/address_decoder.h"
#include "interconnect/arbitration_policy.h"
#include "interconnect/burst_splitter.h"
#include "interconnect/dma_fabric.h"
#include "memory/qemu_ram_backend.h"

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

class MockRam : public SecureMemory {
public:
    MockRam(uint64_t base, uint64_t size) : base_(base), size_(size) {}
    int fail_after_chunks = -1;
    int calls = 0;
    int chunks_done = 0;

    bool read(uint32_t addr, void *buf, size_t len) override
    {
        if (!enter(addr, len)) return false;
        uint8_t *p = static_cast<uint8_t *>(buf);
        for (size_t i = 0; i < len; ++i) {
            auto it = bytes_.find(static_cast<uint32_t>(addr + i));
            p[i] = it == bytes_.end() ? 0 : it->second;
        }
        return true;
    }
    bool write(uint32_t addr, const void *buf, size_t len) override
    {
        if (!enter(addr, len)) return false;
        const uint8_t *p = static_cast<const uint8_t *>(buf);
        for (size_t i = 0; i < len; ++i) {
            bytes_[static_cast<uint32_t>(addr + i)] = p[i];
        }
        return true;
    }
    uint8_t at(uint32_t addr) const
    {
        auto it = bytes_.find(addr);
        return it == bytes_.end() ? 0 : it->second;
    }

private:
    bool enter(uint32_t addr, size_t len)
    {
        calls++;
        if (fail_after_chunks >= 0 && chunks_done >= fail_after_chunks) {
            return false;
        }
        if (addr < base_ || addr >= base_ + size_ ||
            static_cast<uint64_t>(len) > size_ - (addr - base_)) {
            return false;
        }
        chunks_done++;
        return true;
    }
    uint64_t base_;
    uint64_t size_;
    std::map<uint32_t, uint8_t> bytes_;
};

static AddressRegion make_region(const std::string &id, uint64_t base,
                                 uint64_t size, const char *owner = "qemu",
                                 const char *cpu = "rw", const char *dma = "rw")
{
    AddressRegion r;
    r.id = id;
    r.name = id;
    r.base = base;
    r.size = size;
    r.kind = RegionKind::Ram;
    r.owner = owner;
    r.cpu_access = cpu;
    r.dma_access = dma;
    r.backend = "qemu_ram";
    r.security_policy = "none";
    r.reset_policy = "domain";
    r.mapping_owner = owner == std::string("qemu") ? "qemu_machine" : "none";
    if (owner == std::string("qemu")) {
        r.backend_addr_limit = 1ULL << 32;
    }
    return r;
}

class DenyFirewall : public DmaFirewallHook {
public:
    DmaError check(const DmaRequest &) override { return DmaError::ConfigError; }
};

class OffsetSmmu : public DmaSmmuHook {
public:
    DmaError translate(const DmaRequest &, uint64_t address, size_t,
                       uint64_t &out) override
    {
        if (address == 0x70000000ULL) {
            out = 0x80000000ULL;
            return DmaError::Ok;
        }
        out = address;
        return DmaError::Ok;
    }
};

class DenyPostPolicy : public PostTranslationPolicy {
public:
    DmaError check(const AddressRegion &, const DmaRequest &, uint64_t,
                   size_t) override
    {
        return DmaError::ConfigError;
    }
};

class RecordingFirewall : public DmaFirewallHook {
public:
    DmaAccessType seen = DmaAccessType::Read;
    int calls = 0;
    DmaError check(const DmaRequest &request) override
    {
        seen = request.attributes.access_type;
        calls++;
        return DmaError::Ok;
    }
};

class RecordingSmmu : public DmaSmmuHook {
public:
    DmaAccessType seen = DmaAccessType::Read;
    int calls = 0;
    DmaError translate(const DmaRequest &request, uint64_t address, size_t,
                       uint64_t &out) override
    {
        seen = request.attributes.access_type;
        calls++;
        out = address;
        return DmaError::Ok;
    }
};

class DenyWriteFirewall : public DmaFirewallHook {
public:
    DmaError check(const DmaRequest &request) override
    {
        return request.attributes.access_type == DmaAccessType::Write
            ? DmaError::ConfigError : DmaError::Ok;
    }
};

static DmaRequest make_request(uint64_t addr, DmaCommand cmd,
                               const DmaPayloadHandle &payload, size_t len)
{
    DmaRequest r;
    r.address = addr;
    r.command = cmd;
    r.payload = payload;
    r.length = len;
    r.attributes.logical_master_id = 5;
    r.attributes.stream_id = 0x10;
    return r;
}

static void test_split_and_decode()
{
    SocAddressMap map;
    std::string err;
    CHECK(map.add_region(make_region("r0", 0x80000000ULL, 0x1000), &err));
    CHECK(map.add_region(make_region("r1", 0x80001000ULL, 0x1000), &err));
    AddressDecoder dec(map);
    CHECK(dec.decode(0x80000000ULL, 0x1000).ok);
    CHECK(!dec.decode(0x80001000ULL, 0x1001).ok);
    CHECK(!dec.decode(0x80002000ULL, 0x10).ok);

    DmaPayloadHandle payload = std::make_shared<DmaPayload>(0x100, 0xaa);
    BurstSplitter splitter({16, 16, 1});  // max 16 bytes per burst
    auto bursts = splitter.split(0x80000ff0ULL, 0x20, payload, 0, 7, &map);
    CHECK(bursts.size() == 2);
    CHECK(bursts[0].length == 0x10 && bursts[0].address == 0x80000ff0ULL);
    CHECK(bursts[1].length == 0x10 && bursts[1].address == 0x80001000ULL);
    CHECK(bursts[0].payload == payload && bursts[1].payload == payload);
    payload.reset();
    CHECK(bursts[0].payload != nullptr && bursts[0].payload->size() == 0x100);
}

static void test_arbitration()
{
    // Direct unit test of the standalone WRR primitive (not fabric queueing).
    ArbitrationPolicy arb;
    std::vector<uint16_t> masters = {1, 2, 3};
    int counts[3] = {};
    for (int i = 0; i < 30; ++i) {
        uint16_t m = 0;
        CHECK(arb.pick(1, masters, m));
        counts[m - 1]++;
    }
    CHECK(counts[0] == 10 && counts[1] == 10 && counts[2] == 10);
    arb.reset();
    arb.set_weight(1, 1, 1);
    arb.set_weight(1, 2, 2);
    arb.set_weight(1, 3, 1);
    int wcounts[3] = {};
    for (int i = 0; i < 40; ++i) {
        uint16_t m = 0;
        CHECK(arb.pick(1, masters, m));
        wcounts[m - 1]++;
    }
    CHECK(wcounts[0] == 10 && wcounts[1] == 20 && wcounts[2] == 10);
    std::vector<uint16_t> empty;
    uint16_t m = 0;
    CHECK(!arb.pick(1, empty, m));
}

static void test_fabric_pipeline()
{
    SocAddressMap map;
    std::string err;
    CHECK(map.add_region(make_region("dram", 0x80000000ULL, 0x10000), &err));
    MockRam ram(0x80000000ULL, 0x10000);
    QemuRamBackend backend(&ram, 0x80000000ULL, 0x10000);
    MemoryService mem(&map);
    CHECK(mem.attach_target("dram", &backend, &err));

    DmaFabricConfig cfg;
    cfg.setup_latency_ns = 10.0;
    cfg.link_bytes_per_second = 8e9;
    DmaFabric fabric(map, mem, cfg);
    CHECK(fabric.fabric_transfer_ns(256) == 42.0);
    std::vector<uint32_t> stages;
    fabric.set_stage_observer([&](uint32_t s) { stages.push_back(s); });

    DmaPayloadHandle wr = std::make_shared<DmaPayload>(1024, 0x5a);
    DmaRequest req = make_request(0x80000000ULL, DmaCommand::Write, wr, 1024);
    DmaFabricResult res = fabric.submit(req);
    CHECK(res.ok());
    CHECK(res.bytes_completed == 1024);
    CHECK(res.bursts_total == 4);
    CHECK(res.bursts_completed == 4);
    CHECK(stages == std::vector<uint32_t>({1, 2, 3, 4, 5, 6, 7, 8, 9}));
    CHECK(ram.at(0x80000000u) == 0x5a);
    CHECK(res.fabric_transfer_ns == 4.0 * 42.0);

    wr.reset();
    CHECK(ram.calls > 0);

    DmaPayloadHandle rd = std::make_shared<DmaPayload>(1024, 0);
    DmaRequest rreq = make_request(0x80000000ULL, DmaCommand::Read, rd, 1024);
    CHECK(fabric.submit(rreq).ok());
    for (uint8_t b : *rd) {
        CHECK(b == 0x5a);
    }

    // Firewall denial stops at stage 2 with no target side effect.
    int calls_before = ram.calls;
    DenyFirewall deny;
    fabric.set_firewall_hook(&deny);
    stages.clear();
    DmaFabricResult denied = fabric.submit(req);
    CHECK(denied.error == DmaError::ConfigError);
    CHECK(stages == std::vector<uint32_t>({1, 2}));
    CHECK(ram.calls == calls_before);
    fabric.set_firewall_hook(nullptr);

    // Stage-6 PostTranslationPolicy denial stops before queue/target.
    DenyPostPolicy post;
    fabric.set_post_translation_policy(&post);
    stages.clear();
    DmaFabricResult pdenied = fabric.submit(req);
    CHECK(pdenied.error == DmaError::ConfigError);
    CHECK(stages == std::vector<uint32_t>({1, 2, 3, 4, 5, 6}));
    CHECK(ram.calls == calls_before);
    fabric.set_post_translation_policy(nullptr);

    // Stage-4 SMMU hook maps IOVA 0x70000000 to PA 0x80000000.
    OffsetSmmu smmu;
    fabric.set_smmu_hook(&smmu);
    DmaPayloadHandle h = std::make_shared<DmaPayload>(256, 0x77);
    DmaRequest mapped = make_request(0x70000000ULL, DmaCommand::Write, h, 256);
    CHECK(fabric.submit(mapped).ok());
    CHECK(ram.at(0x80000000u) == 0x77);
    fabric.set_smmu_hook(nullptr);

    // Queue-full rejection occurs before any target side effect.
    DmaFabricConfig tiny = cfg;
    tiny.per_master_queue = 1;
    DmaFabric small_fabric(map, mem, tiny);
    calls_before = ram.calls;
    DmaPayloadHandle qp = std::make_shared<DmaPayload>(512, 0x22);
    DmaFabricResult qf = small_fabric.submit(
        make_request(0x80000000ULL, DmaCommand::Write, qp, 512));
    CHECK(qf.error == DmaError::QueueFull);
    CHECK(ram.calls == calls_before);

    // Target backend failure after first burst reports exact partial progress.
    MockRam fail_ram(0x80000000ULL, 0x10000);
    fail_ram.fail_after_chunks = 1;
    QemuRamBackend fail_backend(&fail_ram, 0x80000000ULL, 0x10000);
    MemoryService fail_mem(&map);
    CHECK(fail_mem.attach_target("dram", &fail_backend, &err));
    DmaFabric fail_fabric(map, fail_mem, cfg);
    DmaPayloadHandle fp = std::make_shared<DmaPayload>(1024, 0x11);
    DmaFabricResult fr = fail_fabric.submit(
        make_request(0x80000000ULL, DmaCommand::Write, fp, 1024));
    CHECK(fr.error == DmaError::BusError);
    CHECK(fr.bytes_completed == 256);
    CHECK(fr.bursts_completed == 1);

    // Zero length and null payload validation.
    DmaRequest zero = make_request(0x80000000ULL, DmaCommand::Write, nullptr, 0);
    CHECK(fabric.submit(zero).ok());
    DmaRequest bad = make_request(0x80000000ULL, DmaCommand::Write, nullptr, 4);
    CHECK(fabric.submit(bad).error == DmaError::ConfigError);
}

static void test_command_access_type_derivation()
{
    SocAddressMap map;
    std::string err;
    CHECK(map.add_region(make_region("dram", 0x80000000ULL, 0x10000), &err));
    MockRam ram(0x80000000ULL, 0x10000);
    QemuRamBackend backend(&ram, 0x80000000ULL, 0x10000);
    MemoryService mem(&map);
    CHECK(mem.attach_target("dram", &backend, &err));
    DmaFabric fabric(map, mem);

    RecordingFirewall firewall;
    RecordingSmmu smmu;
    fabric.set_firewall_hook(&firewall);
    fabric.set_smmu_hook(&smmu);

    // Write command with default (Read) attribute is seen as Write downstream.
    DmaPayloadHandle wr = std::make_shared<DmaPayload>(64, 0x3c);
    DmaRequest wreq = make_request(0x80000000ULL, DmaCommand::Write, wr, 64);
    CHECK(wreq.attributes.access_type == DmaAccessType::Read);
    CHECK(fabric.submit(wreq).ok());
    CHECK(firewall.calls == 1 && firewall.seen == DmaAccessType::Write);
    CHECK(smmu.calls == 1 && smmu.seen == DmaAccessType::Write);
    CHECK(ram.at(0x80000000u) == 0x3c);

    // Read command overrides a stale Write attribute and is seen as Read.
    DmaPayloadHandle rd = std::make_shared<DmaPayload>(64, 0);
    DmaRequest rreq = make_request(0x80000000ULL, DmaCommand::Read, rd, 64);
    rreq.attributes.access_type = DmaAccessType::Write;
    CHECK(fabric.submit(rreq).ok());
    CHECK(firewall.calls == 2 && firewall.seen == DmaAccessType::Read);
    CHECK(smmu.calls == 2 && smmu.seen == DmaAccessType::Read);
    CHECK((*rd)[0] == 0x3c);

    // Write-mode deny hook faults before any target side effect.
    fabric.set_smmu_hook(nullptr);
    DenyWriteFirewall deny_write;
    fabric.set_firewall_hook(&deny_write);
    ram.calls = 0;
    DmaPayloadHandle blocked = std::make_shared<DmaPayload>(64, 0x99);
    DmaRequest wreq2 = make_request(0x80000000ULL, DmaCommand::Write,
                                    blocked, 64);
    CHECK(wreq2.attributes.access_type == DmaAccessType::Read);
    DmaFabricResult denied = fabric.submit(wreq2);
    CHECK(denied.error == DmaError::ConfigError);
    CHECK(ram.calls == 0);
    CHECK(ram.at(0x80000000u) == 0x3c);

    // The same hook still allows a Read command through.
    DmaPayloadHandle ok_read = std::make_shared<DmaPayload>(64, 0);
    CHECK(fabric.submit(make_request(0x80000000ULL, DmaCommand::Read,
                                     ok_read, 64)).ok());
    CHECK((*ok_read)[0] == 0x3c);
}

int sc_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    test_split_and_decode();
    test_arbitration();
    test_fabric_pipeline();
    test_command_access_type_derivation();
    if (failures) {
        std::fprintf(stderr, "FABRIC TESTS FAILED: %d\n", failures);
        return 1;
    }
    std::printf("ALL FABRIC TESTS PASSED\n");
    return 0;
}
