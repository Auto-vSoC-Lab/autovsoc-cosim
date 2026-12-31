#include <systemc>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "memory/boot_rom.h"
#include "memory/legacy_memory_adapter.h"
#include "memory/memory_service.h"
#include "memory/qemu_ram_backend.h"
#include "memory/sparse_memory.h"
#include "memory/sram.h"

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
    MockRam(uint64_t base, uint64_t size, uint64_t limit = (1ULL << 32))
        : base_(base), size_(size), limit_(limit)
    {
    }

    bool read(uint32_t addr, void *buf, size_t len) override
    {
        if (!enter(addr, len)) {
            return false;
        }
        uint8_t *p = static_cast<uint8_t *>(buf);
        for (size_t i = 0; i < len; ++i) {
            auto it = bytes_.find(static_cast<uint32_t>(addr + i));
            p[i] = it == bytes_.end() ? 0 : it->second;
        }
        return true;
    }

    bool write(uint32_t addr, const void *buf, size_t len) override
    {
        if (!enter(addr, len)) {
            return false;
        }
        const uint8_t *p = static_cast<const uint8_t *>(buf);
        for (size_t i = 0; i < len; ++i) {
            bytes_[static_cast<uint32_t>(addr + i)] = p[i];
        }
        return true;
    }

    // Direct CPU-style access for visibility tests (does not count as DMA chunk).
    void cpu_write(uint32_t addr, const uint8_t *buf, size_t len)
    {
        for (size_t i = 0; i < len; ++i) {
            bytes_[addr + i] = buf[i];
        }
    }
    void cpu_read(uint32_t addr, uint8_t *buf, size_t len) const
    {
        for (size_t i = 0; i < len; ++i) {
            auto it = bytes_.find(static_cast<uint32_t>(addr + i));
            buf[i] = it == bytes_.end() ? 0 : it->second;
        }
    }

    int chunk_calls() const { return chunk_calls_; }
    int chunks_done() const { return chunks_done_; }
    int fail_after_chunks = -1;

private:
    bool enter(uint32_t addr, size_t len)
    {
        chunk_calls_++;
        if (fail_after_chunks >= 0 && chunks_done_ >= fail_after_chunks) {
            return false;
        }
        if (addr < base_ || addr >= base_ + size_ ||
            static_cast<uint64_t>(addr) >= limit_ ||
            static_cast<uint64_t>(len) > limit_ - static_cast<uint64_t>(addr)) {
            return false;
        }
        chunks_done_++;
        return true;
    }

    uint64_t base_;
    uint64_t size_;
    uint64_t limit_;
    int chunk_calls_ = 0;
    int chunks_done_ = 0;
    std::map<uint32_t, uint8_t> bytes_;
};

static MemoryRequest make_req(uint64_t addr, uint8_t *data, size_t len,
                              MemoryInitiator initiator = MemoryInitiator::Dma,
                              SecurityState security = SecurityState::NonSecure)
{
    MemoryRequest r;
    r.address = addr;
    r.data = data;
    r.length = len;
    r.attributes.initiator = initiator;
    r.attributes.security = security;
    return r;
}

static void test_sparse_and_sram()
{
    const uint64_t base = 0x100000000ULL;  // 4 GiB: internal 64-bit target
    SparseMemory sparse(base, 0x4000, 4096, 8192);
    std::vector<uint8_t> write_data(5000, 0x5a);
    MemoryRequest w = make_req(base + 3000, write_data.data(), write_data.size());
    MemoryResult r = sparse.write(w);
    CHECK(r.ok());
    CHECK(r.bytes_completed == write_data.size());
    CHECK(sparse.allocated_bytes() == 8192);  // two pages
    std::vector<uint8_t> read_data(write_data.size(), 0);
    MemoryRequest rd = make_req(base + 3000, read_data.data(), read_data.size());
    CHECK(sparse.read(rd).ok());
    CHECK(read_data == write_data);
    std::vector<uint8_t> zeros(16, 0xff);
    MemoryRequest zr = make_req(base + 0x3f00, zeros.data(), zeros.size());
    CHECK(sparse.read(zr).ok());
    for (uint8_t b : zeros) {
        CHECK(b == 0);
    }
    sparse.set_read_only(true);
    uint8_t x = 1;
    MemoryRequest ro = make_req(base, &x, 1);
    CHECK(sparse.write(ro).error == MemoryError::ReadOnly);
    CHECK(sparse.read(ro).error == MemoryError::Ok);
    sparse.reset();
    CHECK(sparse.allocated_bytes() == 0);

    SparseMemory limited(base, 0x4000, 4096, 4096);
    std::vector<uint8_t> two_pages(8192, 0x66);
    MemoryResult lr = limited.write(
        make_req(base, two_pages.data(), two_pages.size()));
    CHECK(lr.error == MemoryError::LimitExceeded);
    CHECK(lr.bytes_completed == 4096);  // first page committed, second rejected

    SramTarget sram(0x02000000ULL, 0x1000);
    uint8_t in[4] = {1, 2, 3, 4};
    uint8_t out[4] = {};
    MemoryRequest sw = make_req(0x02000000ULL, in, 4);
    MemoryRequest sr = make_req(0x02000000ULL, out, 4);
    CHECK(sram.write(sw).ok());
    CHECK(sram.read(sr).ok());
    CHECK(std::memcmp(in, out, 4) == 0);
    sram.reset();
    std::memset(out, 0xaa, 4);
    CHECK(sram.read(sr).ok());
    for (uint8_t b : out) {
        CHECK(b == 0);
    }
    SramTarget ro_sram(0x02001000ULL, 0x1000, true);
    CHECK(ro_sram.write(make_req(0x02001000ULL, in, 4)).error ==
          MemoryError::ReadOnly);
}

static void test_boot_rom_and_qemu_backend()
{
    MockRam rom(0x00000000ULL, 0x1000);
    const uint8_t image[4] = {0x10, 0x20, 0x30, 0x40};
    rom.cpu_write(0, image, 4);
    BootRomTarget boot(0x00000000ULL, 0x1000, &rom);
    uint8_t got[4] = {};
    CHECK(boot.read(make_req(0, got, 4)).ok());
    CHECK(std::memcmp(got, image, 4) == 0);
    CHECK(boot.write(make_req(0, got, 4)).error == MemoryError::ReadOnly);

    MockRam ram(0x80000000ULL, 0x80000000ULL);
    QemuRamBackend backend(&ram, 0x80000000ULL, 0x80000000ULL);
    std::vector<uint8_t> data(8192 + 100, 0x33);
    MemoryRequest req = make_req(0x80000000ULL, data.data(), data.size());
    MemoryResult res = backend.write(req);
    CHECK(res.ok());
    CHECK(res.bytes_completed == data.size());
    CHECK(res.chunks_completed == 3);  // 4096 + 4096 + 100
    std::vector<uint8_t> back(data.size(), 0);
    CHECK(backend.read(make_req(0x80000000ULL, back.data(), back.size())).ok());
    CHECK(back == data);

    // 4 GiB boundary / overflow / crossing rejection before any side effect.
    int before = ram.chunk_calls();
    std::vector<uint8_t> buf(0x1000, 0x77);
    MemoryResult cross = backend.write(make_req(0xfffff000ULL, buf.data(), 0x2000));
    CHECK(cross.error == MemoryError::AddressError);
    CHECK(cross.bytes_completed == 0);
    CHECK(ram.chunk_calls() == before);
    MemoryResult high = backend.write(make_req(0x100000000ULL, buf.data(), 0x10));
    CHECK(high.error == MemoryError::AddressError);
    CHECK(backend.write(make_req(0x80000000ULL, buf.data(), 0x10)).ok());
    CHECK(backend.write(make_req(0x7ffffff0ULL, buf.data(), 0x10)).error ==
          MemoryError::AddressError);

    // Multi-chunk backend failure: count only fully completed chunks.
    MockRam fail_ram(0x80000000ULL, 0x100000ULL);
    fail_ram.fail_after_chunks = 1;
    QemuRamBackend fail_backend(&fail_ram, 0x80000000ULL, 0x100000ULL);
    std::vector<uint8_t> fail_data(8192, 0x44);
    MemoryResult fr = fail_backend.write(
        make_req(0x80000000ULL, fail_data.data(), fail_data.size()));
    CHECK(fr.error == MemoryError::BackendError);
    CHECK(fr.bytes_completed == 4096);
    CHECK(fr.chunks_completed == 1);
    CHECK(fail_ram.chunks_done() == 1);

    // Option B: earlier valid segment commits; later rejected segment has no
    // side effect and does not roll back the prior committed segment.
    MockRam seq_ram(0x80000000ULL, 0x80000000ULL);
    QemuRamBackend seq_backend(&seq_ram, 0x80000000ULL, 0x80000000ULL);
    std::vector<uint8_t> seg0(0x1000, 0xa5);
    MemoryResult r0 = seq_backend.write(
        make_req(0x80000000ULL, seg0.data(), seg0.size()));
    CHECK(r0.ok() && r0.bytes_completed == 0x1000);
    std::vector<uint8_t> seg1(0x1000, 0xb6);
    MemoryResult r1 = seq_backend.write(
        make_req(0xfffff000ULL, seg1.data(), 0x2000));
    CHECK(r1.error == MemoryError::AddressError && r1.bytes_completed == 0);
    uint8_t check[4] = {};
    seq_ram.cpu_read(0x80000000ULL, check, 4);
    for (uint8_t b : check) {
        CHECK(b == 0xa5);
    }
}

static void test_memory_service_and_legacy_adapter()
{
    SocAddressMap map;
    AddressRegion dram;
    dram.id = "dram";
    dram.name = "DRAM";
    dram.base = 0x80000000ULL;
    dram.size = 0x100000ULL;
    dram.kind = RegionKind::Ram;
    dram.owner = "qemu";
    dram.cpu_access = "rw";
    dram.dma_access = "rw";
    dram.backend = "qemu_ram";
    dram.security_policy = "none";
    dram.reset_policy = "ddr";
    dram.mapping_owner = "qemu_machine";
    dram.backend_addr_limit = 1ULL << 32;
    std::string err;
    CHECK(map.add_region(dram, &err));

    AddressRegion scratch;
    scratch.id = "scratch";
    scratch.name = "SystemC scratch SRAM";
    scratch.base = 0x60000000ULL;
    scratch.size = 0x10000ULL;
    scratch.kind = RegionKind::Ram;
    scratch.owner = "systemc";
    scratch.cpu_access = "none";
    scratch.dma_access = "rw";
    scratch.backend = "sparse";
    scratch.mapping_owner = "none";
    CHECK(map.add_region(scratch, &err));

    AddressRegion sec;
    sec.id = "sec";
    sec.name = "Secure SRAM";
    sec.base = 0x62000000ULL;
    sec.size = 0x1000ULL;
    sec.kind = RegionKind::Ram;
    sec.owner = "systemc";
    sec.cpu_access = "none";
    sec.dma_access = "rw";
    sec.backend = "sram";
    sec.security_policy = "secure";
    sec.mapping_owner = "none";
    CHECK(map.add_region(sec, &err));

    MockRam ram(0x80000000ULL, 0x100000ULL);
    QemuRamBackend qbb(&ram, 0x80000000ULL, 0x100000ULL);
    SparseMemory sparse(0x60000000ULL, 0x10000ULL);
    SramTarget secure_sram(0x62000000ULL, 0x1000ULL);

    MemoryService svc(&map);
    CHECK(svc.attach_target("dram", &qbb, &err));
    CHECK(!svc.attach_target("dram", &qbb, &err));
    CHECK(svc.attach_target("scratch", &sparse, &err));
    CHECK(svc.attach_target("sec", &secure_sram, &err));
    CHECK(svc.validate(&err));

    uint8_t data[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    uint8_t out[8] = {};
    CHECK(svc.write(make_req(0x80000000ULL, data, 8,
                             MemoryInitiator::Cpu)).ok());
    CHECK(svc.read(make_req(0x80000000ULL, out, 8,
                           MemoryInitiator::Cpu)).ok());
    CHECK(std::memcmp(data, out, 8) == 0);

    // SystemC target is DMA-only by policy; CPU access denied with no effect.
    CHECK(svc.write(make_req(0x60000000ULL, data, 8,
                             MemoryInitiator::Cpu)).error ==
          MemoryError::PermissionDenied);
    CHECK(svc.write(make_req(0x60000000ULL, data, 8,
                             MemoryInitiator::Dma)).ok());
    CHECK(svc.read(make_req(0x60000000ULL, out, 8,
                           MemoryInitiator::Dma)).ok());
    CHECK(std::memcmp(data, out, 8) == 0);

    // Secure policy requires secure attribute.
    CHECK(svc.write(make_req(0x62000000ULL, data, 8, MemoryInitiator::Dma,
                             SecurityState::NonSecure)).error ==
          MemoryError::PermissionDenied);
    CHECK(svc.write(make_req(0x62000000ULL, data, 8, MemoryInitiator::Dma,
                             SecurityState::Secure)).ok());

    // Unmapped / crossing region boundary / null buffer.
    CHECK(svc.read(make_req(0x70000000ULL, out, 8)).error ==
          MemoryError::Unmapped);
    CHECK(svc.write(make_req(0x800ffff0ULL, data, 0x20)).error ==
          MemoryError::AddressError);
    CHECK(svc.read(make_req(0x80000000ULL, nullptr, 8)).error ==
          MemoryError::NullBuffer);

    // Cache visibility contract/report modes.
    CHECK(svc.cache_visibility_mode() == "simulation");
    CHECK(!svc.cache_maintenance_modeled());
    svc.set_cache_visibility_mode("hardware_oriented", &err);
    CHECK(svc.cache_visibility_mode() == "hardware_oriented");
    CHECK(std::string(svc.cache_maintenance_policy()).find("no hardware coherency") !=
          std::string::npos);
    std::string bad;
    svc.set_cache_visibility_mode("bogus", &bad);
    CHECK(!bad.empty());

    // Simulation visibility sequence: CPU write -> DMA read -> DMA write -> CPU read.
    MockRam shared(0x80000000ULL, 0x100000ULL);
    QemuRamBackend shared_qbb(&shared, 0x80000000ULL, 0x100000ULL);
    MemoryService svc2(&map);
    CHECK(svc2.attach_target("dram", &shared_qbb, &err));
    const uint8_t src[4] = {0xde, 0xad, 0xbe, 0xef};
    shared.cpu_write(0x80000000ULL, src, 4);
    uint8_t dma_read[4] = {};
    CHECK(svc2.read(make_req(0x80000000ULL, dma_read, 4)).ok());
    CHECK(std::memcmp(src, dma_read, 4) == 0);
    uint8_t dst[4] = {0x11, 0x22, 0x33, 0x44};
    CHECK(svc2.write(make_req(0x80000010ULL, dst, 4)).ok());
    uint8_t cpu_read[4] = {};
    shared.cpu_read(0x80000010ULL, cpu_read, 4);
    CHECK(std::memcmp(dst, cpu_read, 4) == 0);

    // Legacy adapter preserves 32-bit SecureMemory behavior and error mapping.
    MemoryAttributes attrs;
    attrs.initiator = MemoryInitiator::Dma;
    LegacyMemoryAdapter adapter(svc, attrs);
    CHECK(adapter.write(0x60000000ULL, data, 8));
    CHECK(adapter.read(0x60000000ULL, out, 8));
    CHECK(std::memcmp(data, out, 8) == 0);
    CHECK(to_dma_error(MemoryError::NullBuffer) == DmaError::NullBuffer);
    CHECK(to_dma_error(MemoryError::AddressError) == DmaError::RangeError);
    CHECK(to_dma_error(MemoryError::BackendError) == DmaError::BusError);
}

int sc_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    test_sparse_and_sram();
    test_boot_rom_and_qemu_backend();
    test_memory_service_and_legacy_adapter();
    if (failures) {
        std::fprintf(stderr, "MEMORY TESTS FAILED: %d\n", failures);
        return 1;
    }
    std::printf("ALL MEMORY TESTS PASSED\n");
    return 0;
}
