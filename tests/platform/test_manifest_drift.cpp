#include <systemc>
#include <cstdio>
#include <cstring>
#include <string>

#include "infrastructure/device_map.h"
#include "infrastructure/mini_json.h"
#include "infrastructure/soc_address_map.h"
#include "infrastructure/soc_address_map_generated.h"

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

int sc_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    std::string err;
    JsonValue root;
    CHECK(load_json_file("configs/soc_address_map.json", root, err));
    const JsonValue *regions = root.find("regions");
    CHECK(regions && regions->type == JsonValue::Type::Array);
    if (regions) {
        CHECK(regions->array.size() ==
              AUTOVSOC_SOC_ADDRESS_MAP_REGION_COUNT);
    }
    const JsonValue *mv = root.find("manifest_version");
    CHECK(mv && mv->type == JsonValue::Type::String);
    if (mv) {
        CHECK(mv->string == AUTOVSOC_SOC_ADDRESS_MAP_MANIFEST_VERSION);
    }
    const JsonValue *sv = root.find("schema_version");
    CHECK(sv && sv->type == JsonValue::Type::Integer);
    if (sv) {
        CHECK(sv->integer == AUTOVSOC_SOC_ADDRESS_MAP_SCHEMA_VERSION);
    }
    CHECK(AUTOVSOC_SOC_ADDRESS_MAP_GENERATOR_VERSION == 1);
    CHECK(std::strlen(AUTOVSOC_SOC_ADDRESS_MAP_HASH) == 64);

    SocAddressMap map;
    CHECK(SocAddressMap::load_manifest("configs/soc_address_map.json", map, &err));
    CHECK(map.validate_legacy(&err));
    for (size_t i = 0; i < device_map_count(); i++) {
        const DeviceMapEntry &d = device_map()[i];
        const AddressRegion *r = map.find_by_address(d.mmio_base);
        CHECK(r && r->base == d.mmio_base && r->size == d.mmio_size);
        CHECK(r && r->id == "legacy_dev_" + std::to_string(d.device_id));
    }
    const AddressRegion *dram = map.find_by_id("dram");
    CHECK(dram && dram->base == 0x80000000ULL &&
          dram->size == (1ULL << 30));
    CHECK(map.find_by_id("gpex_ecam") &&
          map.find_by_id("gpex_ecam")->base == 0x40000000ULL);
    CHECK(map.find_by_id("smmu_poc") &&
          map.find_by_id("smmu_poc")->base == 0x12000000ULL);

    JsonValue ip;
    CHECK(load_json_file("configs/ip_manifest.json", ip, err));
    const JsonValue *groups = ip.find("groups");
    CHECK(groups && groups->type == JsonValue::Type::Array);
    if (groups) {
        for (const JsonValue &g : groups->array) {
            CHECK(g.find("mmio_base") == nullptr);
            CHECK(g.find("mmio_size") == nullptr);
            const JsonValue *rid = g.find("region_id");
            CHECK(rid && rid->type == JsonValue::Type::String);
            if (rid) {
                CHECK(map.find_by_id(rid->string) != nullptr);
            }
        }
    }
    if (failures) {
        std::fprintf(stderr, "MANIFEST DRIFT TESTS FAILED: %d\n", failures);
        return 1;
    }
    std::printf("MANIFEST DRIFT TESTS PASSED\n");
    return 0;
}
