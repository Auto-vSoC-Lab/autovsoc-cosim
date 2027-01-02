#include <systemc>
#include <cstdio>
#include <cstring>
#include <vector>

#include "memory/dram_controller.h"
#include "memory/sram.h"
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

class FailingTarget : public MemoryTarget {
public:
    const char *name() const override { return "failing"; }
    MemoryResult read(const MemoryRequest &r) override
    {
        MemoryResult x;
        x.error = fail ? MemoryError::BackendError : MemoryError::Ok;
        x.bytes_completed = fail ? 0 : r.length;
        return x;
    }
    MemoryResult write(const MemoryRequest &r) override
    {
        return read(r);
    }
    bool fail = false;
};

static MemoryRequest req(uint64_t addr, uint8_t *data, size_t len)
{
    MemoryRequest r;
    r.address = addr;
    r.data = data;
    r.length = len;
    return r;
}

static void test_dram()
{
    SparseMemory backend(0x80000000ULL, 0x40000ULL);
    DramTimingConfig cfg;
    DramController dram(&backend, 0x80000000ULL, 0x40000ULL, cfg);
    std::vector<uint8_t> data(128, 0x5a);
    std::vector<uint8_t> out(128, 0);

    MemoryResult r0 = dram.write(req(0x80000000ULL, data.data(), data.size()));
    CHECK(r0.ok());
    CHECK(r0.service_time_ns >= cfg.row_active_min_ns);
    CHECK(dram.stats().row_misses == 1);
    MemoryResult r1 = dram.write(req(0x80000000ULL, data.data(), data.size()));
    CHECK(r1.ok());
    CHECK(r1.service_time_ns < r0.service_time_ns);
    CHECK(dram.stats().row_hits == 1);

    // Different row in same bank: precharge + activate increases service time.
    // Row index uses address bits above 16; 0x80010000 is a different row.
    MemoryResult r2 = dram.write(req(0x80010000ULL, data.data(), data.size()));
    CHECK(r2.ok());
    CHECK(r2.service_time_ns > r1.service_time_ns);
    CHECK(dram.stats().row_conflicts == 1);

    // Data integrity and reset behavior: bytes preserved, controller state reset.
    MemoryResult rd = dram.read(req(0x80000000ULL, out.data(), out.size()));
    CHECK(rd.ok());
    CHECK(out == data);
    dram.reset();
    CHECK(dram.stats().requests == 0);
    std::vector<uint8_t> check(128, 0);
    CHECK(backend.read(req(0x80000000ULL, check.data(), check.size())).ok());
    CHECK(check == data);

    // Address range validation.
    CHECK(dram.read(req(0x80000000ULL - 0x1000, out.data(), 8)).error ==
          MemoryError::AddressError);
    CHECK(dram.read(req(0x8003fff0ULL, out.data(), 0x20)).error ==
          MemoryError::AddressError);

    // Backend error propagates with no fake success.
    FailingTarget ft;
    ft.fail = true;
    DramController fdram(&ft, 0x80000000ULL, 0x40000ULL, cfg);
    MemoryResult fr = fdram.write(req(0x80000000ULL, data.data(), 8));
    CHECK(fr.error == MemoryError::BackendError);
    CHECK(fr.bytes_completed == 0);
}

static void expect_rejected_config(const DramTimingConfig &cfg)
{
    SparseMemory backend(0x80000000ULL, 0x40000ULL);
    DramController dram(&backend, 0x80000000ULL, 0x40000ULL, cfg);
    std::vector<uint8_t> data(32, 0xa5);
    std::vector<uint8_t> out(32, 0);
    MemoryResult w = dram.write(req(0x80000000ULL, data.data(), data.size()));
    CHECK(w.error == MemoryError::AddressError);
    CHECK(w.bytes_completed == 0);
    MemoryResult r = dram.read(req(0x80000000ULL, out.data(), out.size()));
    CHECK(r.error == MemoryError::AddressError);
    CHECK(r.bytes_completed == 0);
    CHECK(dram.stats().requests == 0);
    CHECK(backend.read(req(0x80000000ULL, out.data(), out.size())).ok());
    CHECK(out == std::vector<uint8_t>(32, 0));
}

static void test_dram_config_validation()
{
    DramTimingConfig bad_channels;
    bad_channels.channels = 3;
    expect_rejected_config(bad_channels);

    DramTimingConfig bad_banks;
    bad_banks.banks_per_channel = 3;
    expect_rejected_config(bad_banks);

    DramTimingConfig zero_controllers;
    zero_controllers.controller_count = 0;
    expect_rejected_config(zero_controllers);

    DramTimingConfig multi_controllers;
    multi_controllers.controller_count = 2;
    expect_rejected_config(multi_controllers);

    for (uint32_t count : {8u, 16u, 32u}) {
        DramTimingConfig too_many_channels;
        too_many_channels.channels = count;
        expect_rejected_config(too_many_channels);

        DramTimingConfig too_many_banks;
        too_many_banks.banks_per_channel = count;
        expect_rejected_config(too_many_banks);
    }

    const uint32_t valid_counts[] = {1, 2, 4};
    for (uint32_t channels : valid_counts) {
        for (uint32_t banks : valid_counts) {
            SparseMemory backend(0x80000000ULL, 0x40000ULL);
            DramTimingConfig cfg;
            cfg.channels = channels;
            cfg.banks_per_channel = banks;
            DramController dram(&backend, 0x80000000ULL, 0x40000ULL, cfg);
            std::vector<uint8_t> data(32, 0x3c);
            MemoryResult w = dram.write(
                req(0x80000000ULL, data.data(), data.size()));
            CHECK(w.ok());
            CHECK(dram.stats().requests == 1);
        }
    }

    // 4x4 mapping keeps bank, channel and row fields independent.
    SparseMemory backend(0x80000000ULL, 0x40000ULL);
    DramTimingConfig cfg;
    cfg.channels = 4;
    cfg.banks_per_channel = 4;
    DramController dram(&backend, 0x80000000ULL, 0x40000ULL, cfg);
    std::vector<uint8_t> data(32, 0x4d);
    CHECK(dram.write(req(0x80000000ULL, data.data(), data.size())).ok());
    CHECK(dram.write(req(0x80001000ULL, data.data(), data.size())).ok());
    CHECK(dram.write(req(0x80004000ULL, data.data(), data.size())).ok());
    CHECK(dram.write(req(0x80000000ULL, data.data(), data.size())).ok());
    CHECK(dram.write(req(0x80001000ULL, data.data(), data.size())).ok());
    CHECK(dram.write(req(0x80004000ULL, data.data(), data.size())).ok());
    CHECK(dram.stats().row_misses == 3);
    CHECK(dram.stats().row_hits == 3);
}

int sc_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    test_dram();
    test_dram_config_validation();
    if (failures) {
        std::fprintf(stderr, "DRAM TESTS FAILED: %d\n", failures);
        return 1;
    }
    std::printf("ALL DRAM TESTS PASSED\n");
    return 0;
}
