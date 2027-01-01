#include <systemc>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>

#include "bridge/processor_domain.h"
#include "infrastructure/clock_domain_registry.h"
#include "infrastructure/control_client.h"
#include "infrastructure/device_registry.h"
#include "infrastructure/irq_aggregator.h"
#include "infrastructure/irq_router.h"
#include "infrastructure/power_domain_registry.h"
#include "infrastructure/proxy_manifest.h"
#include "infrastructure/reset_controller.h"
#include "infrastructure/soc_address_map.h"
#include "infrastructure/soc_config_loader.h"
#include "platform/autovsoc_top.h"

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

static bool write_temp(const std::string &name, const std::string &text)
{
    std::ofstream f(name);
    if (!f) {
        return false;
    }
    f << text;
    return true;
}

static void test_config()
{
    SocConfig c;
    std::string err;
    CHECK(load_soc_config("configs/compact.json", c, &err));
    CHECK(c.platform_preset == "compact");
    CHECK(c.dram_bytes == (1ULL << 30));
    CHECK(c.dram_controller_count == 1);
    CHECK(validate_soc_config(c, &err));
    CHECK(dump_soc_config(c).find("platform_preset=compact") != std::string::npos);

    SocConfig v;
    CHECK(load_soc_config("configs/video_validation.json", v, &err));
    CHECK(v.video_camera_inputs == 4);
    SocConfig f;
    CHECK(load_soc_config("configs/fabric_stress.json", f, &err));
    CHECK(f.profile == SimProfile::Timed);
    SocConfig s;
    CHECK(load_soc_config("configs/security_validation.json", s, &err));
    CHECK(s.cache_visibility_mode == "hardware_oriented");

    SocConfig bad = c;
    bad.dma_chunk = 0;
    CHECK(!validate_soc_config(bad, &err));
    bad = c;
    bad.dram_controller_count = 0;
    CHECK(!validate_soc_config(bad, &err));
    bad = c;
    bad.fabric_arbiter = "bogus";
    CHECK(!validate_soc_config(bad, &err));
    bad = c;
    bad.smmu_page_size = 8192;
    CHECK(!validate_soc_config(bad, &err));
    bad = c;
    bad.cache_visibility_mode = "coherent";
    CHECK(!validate_soc_config(bad, &err));

    const std::string p = "/tmp/avs_bad_config.json";
    CHECK(write_temp(p, "{\"schema_version\":1,\"profile\":\"bogus\"}"));
    bad = c;
    CHECK(!load_soc_config(p, bad, &err));
    CHECK(write_temp(p, "{\"schema_version\":1,\"unknown_key\":1}"));
    CHECK(!load_soc_config(p, bad, &err));
    CHECK(write_temp(p, "{\"schema_version\":1,\"fabric\":{\"max_outstanding\":999}}"));
    CHECK(!load_soc_config(p, bad, &err));
    CHECK(write_temp(p, "{\"schema_version\":1,\"memory\":{\"controller_count\":0}}"));
    CHECK(!load_soc_config(p, bad, &err));
    CHECK(write_temp(p, "{not json"));
    CHECK(!load_soc_config(p, bad, &err));
}

static void test_address_map()
{
    SocAddressMap map;
    std::string err;
    CHECK(SocAddressMap::load_manifest("configs/soc_address_map.json", map, &err));
    CHECK(map.validate_legacy(&err));
    const size_t manifest_region_count = map.regions().size();
    CHECK(manifest_region_count >= 30);
    const AddressRegion *r = map.find_by_address(0x24000000);
    CHECK(r && r->id == "legacy_dev_1" && r->size == 0x1000);
    CHECK(map.find_by_id("dram") != nullptr);
    CHECK(map.find_by_address(0x80000000 + (1ULL << 30) - 1) != nullptr);
    CHECK(map.find_by_address(0xffffffffULL) == nullptr);

    AddressRegion x;
    x.id = "x";
    x.name = "X";
    x.base = 0x40000000;
    x.size = 0x1000;
    x.kind = RegionKind::Ram;
    x.owner = "systemc";
    x.cpu_access = "none";
    x.dma_access = "rw";
    x.backend = "sparse";
    CHECK(!map.add_region(x, &err)); // overlaps GPEX ECAM

    x.id = "dup";
    x.name = "DRAM";
    x.base = 0x60000000;
    x.size = 0x1000;
    CHECK(!map.add_region(x, &err)); // duplicate name
    x.name = "New";
    x.base = 0x60000001;
    CHECK(!map.add_region(x, &err)); // misaligned
    x.base = 0x60000000;
    x.size = 0x3000;
    CHECK(!map.add_region(x, &err)); // non-power-of-two
    x.size = 0x1000;
    x.owner = "systemc";
    x.cpu_access = "rw";
    x.mapping_owner = "none";
    CHECK(!map.add_region(x, &err)); // CPU-visible SystemC needs mapping
    x.cpu_access = "none";
    x.mapping_owner = "none";
    CHECK(map.add_region(x, &err));
    x.id = "x2";
    x.name = "QemuHigh";
    x.base = 0x100000000ULL;
    x.size = 0x1000;
    x.owner = "qemu";
    x.cpu_access = "rw";
    x.dma_access = "rw";
    x.backend = "qemu_ram";
    CHECK(!map.add_region(x, &err)); // qemu_ram > 4GiB

    JsonValue root;
    CHECK(load_json_file("configs/soc_address_map.json", root, err));
    SocAddressMap copy;
    CHECK(SocAddressMap::from_json(root, copy, &err));
    CHECK(copy.regions().size() == manifest_region_count);
}

static void test_registries()
{
    DeviceRegistry devices;
    std::string err;
    CHECK(devices.add_legacy_devices(&err));
    CHECK(devices.entries().size() == 6);
    DeviceEntry d;
    d.device_id = 1;
    d.name = "new-hsm";
    d.region_id = "legacy_dev_1";
    d.owner = "systemc";
    d.legacy = false;
    CHECK(!devices.add_device(d, &err));
    d.device_id = 100;
    d.name = "ProxyGroup";
    d.region_id = "new_region";
    CHECK(devices.add_device(d, &err));
    d.device_id = 100;
    d.name = "ProxyGroupDup";
    d.region_id = "new_region2";
    CHECK(!devices.add_device(d, &err));
    d.device_id = 401;
    d.name = "Reserved";
    d.region_id = "new_region3";
    CHECK(!devices.add_device(d, &err));
    CHECK(devices.find(100) != nullptr);
    CHECK(devices.find(2)->device_id == 2);

    ClockDomainRegistry clocks;
    CHECK(clocks.domains().size() == 9);
    CHECK(clocks.find("app_clk") != nullptr);
    CHECK(clocks.find("ddr_clk") != nullptr);
    ClockDomainEntry ce;
    ce.name = "app_clk";
    CHECK(!clocks.add_domain(ce, &err));
    ce.name = "extra_clk";
    ce.period_ns = -1.0;
    CHECK(!clocks.add_domain(ce, &err));
    ce.period_ns = 10.0;
    CHECK(clocks.add_domain(ce, &err));

    PowerDomainRegistry powers;
    CHECK(powers.has("VDD") && powers.has("VDD_NPU") &&
          powers.has("VDD_SAIL") && powers.has("VDD_SCP"));
    CHECK(PowerDomainRegistry::transition_allowed(PowerState::On,
                                                  PowerState::Off));
    CHECK(!PowerDomainRegistry::transition_allowed(PowerState::Off,
                                                   PowerState::On));
    CHECK(powers.set_state("VDD_NPU", PowerState::Off, &err));
    CHECK(!powers.set_state("VDD_NPU", PowerState::On, &err));
    CHECK(powers.set_state("VDD_NPU", PowerState::Transition, &err));
    CHECK(powers.set_state("VDD_NPU", PowerState::On, &err));
    CHECK(!powers.set_state("NOPE", PowerState::Off, &err));

    IrqRouter irqs;
    CHECK(irqs.sources().size() == 8);
    CHECK(irqs.find(0) && irqs.find(0)->name == "HSM_DONE");
    CHECK(irqs.find(7) && irqs.find(7)->name == "LDC");
    IrqSource s;
    s.source_id = 8;
    s.name = "NEW_IRQ";
    s.target_domain = "app";
    s.vector = 20;
    CHECK(irqs.add_source(s, &err));
    s.name = "NEW_IRQ2";
    CHECK(!irqs.add_source(s, &err));

    IrqAggregator agg;
    CHECK(agg.map_legacy(0, 7, &err));
    uint32_t wire = 0;
    CHECK(agg.wire_for(0, wire) && wire == 7);
    CHECK(!agg.map_legacy(1, 8, &err));
    CHECK(!agg.map_new_wire(8, 30, &err));
    agg.set_qwp2_passed(true);
    CHECK(agg.map_new_wire(8, 30, &err));
    CHECK(agg.wire_for(8, wire) && wire == 30);
    CHECK(!agg.map_new_wire(9, 7, &err));

    ControlClient cc;
    ControlResponse cr = cc.request(1, ControlAction::ResetAssert, 42);
    CHECK(cr.status == ControlStatus::Unsupported);
    cc.set_qwp3_passed(true);
    cr = cc.request(1, ControlAction::ResetAssert, 42);
    CHECK(cr.status == ControlStatus::Ok);
    cr = cc.request(99, ControlAction::Halt, 1);
    CHECK(cr.status == ControlStatus::Error);

    ProcessorDomainRegistry procs;
    CHECK(procs.domains().size() == 4);
    CHECK(procs.find("app") && procs.find("app")->cores == 2);
    CHECK(procs.find("sail") && procs.find("sail")->cores == 2);
    CHECK(procs.find("security") && procs.find("security")->cores == 1);
    CHECK(procs.find("scp") && procs.find("scp")->cores == 1);
    CHECK(procs.find("app")->limitations.size() >= 4);
    CHECK(!procs.control_supported());

    ResetController rc;
    int calls = 0;
    rc.register_domain(ResetDomain::App, [&]() { calls++; });
    rc.register_domain(ResetDomain::Scp, [&]() { calls += 10; });
    CHECK(rc.reset_domain(ResetDomain::App));
    CHECK(!rc.reset_domain(ResetDomain::Video));
    CHECK(calls == 1);
}

static void test_manifest_and_top()
{
    SocAddressMap map;
    std::string err;
    CHECK(SocAddressMap::load_manifest("configs/soc_address_map.json", map, &err));
    ProxyManifest pm;
    CHECK(pm.load("configs/ip_manifest.json", map, &err));
    CHECK(pm.entries().size() == 1);
    CHECK(pm.find(100) != nullptr);
    CHECK(pm.find(100)->region_id == "smmu_sc");

    ProxyManifestEntry e;
    e.group_id = 101;
    e.name = "extra";
    e.rp_device_id = 101;
    e.region_id = "legacy_dev_1";
    e.owner = "systemc";
    e.reset_domain = "security";
    e.qtest_group = "qwp1-extra";
    CHECK(pm.add_entry(e, map, &err));
    CHECK(pm.find(101) != nullptr);
    CHECK(!pm.add_entry(e, map, &err));
    e.group_id = 102;
    e.rp_device_id = 102;
    e.region_id = "missing_region";
    CHECK(!pm.add_entry(e, map, &err));

    const std::string p = "/tmp/avs_bad_ip_manifest.json";
    CHECK(write_temp(p,
        "{\"schema_version\":1,\"manifest_version\":\"1\",\"groups\":[{"
        "\"group_id\":100,\"name\":\"x\",\"rp_device_id\":100,"
        "\"region_id\":\"legacy_dev_1\",\"owner\":\"systemc\","
        "\"qtest_group\":\"q\",\"mmio_base\":\"0x0\"}]}"));
    ProxyManifest bad_pm;
    CHECK(!bad_pm.load(p, map, &err));

    AutoVSocTop top;
    CHECK(top.initialize_defaults(&err));
    CHECK(top.validate(&err));
    CHECK(top.devices.entries().size() == 7);
    CHECK(top.address_map.validate_legacy(&err));
    std::string d1 = top.dump();
    AutoVSocTop top2;
    CHECK(top2.initialize_defaults(&err));
    CHECK(d1 == top2.dump());
    CHECK(d1.find("platform_preset=compact") != std::string::npos);

    AutoVSocTop bad;
    CHECK(!bad.initialize("missing.json", "configs/soc_address_map.json",
                          "configs/ip_manifest.json", &err));
    CHECK(write_temp(p,
        "{\"schema_version\":1,\"platform_preset\":\"x\",\"profile\":\"functional\","
        "\"memory\":{\"dram_bytes\":\"0x20000000\",\"controller_count\":1}}"));
    CHECK(!bad.initialize(p, "configs/soc_address_map.json",
                          "configs/ip_manifest.json", &err));
}

int sc_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    test_config();
    test_address_map();
    test_registries();
    test_manifest_and_top();
    if (failures) {
        std::fprintf(stderr, "PLATFORM TESTS FAILED: %d\n", failures);
        return 1;
    }
    std::printf("ALL PLATFORM TESTS PASSED\n");
    return 0;
}
