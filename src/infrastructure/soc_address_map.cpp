#include "infrastructure/soc_address_map.h"

#include <cerrno>
#include <cstdlib>
#include <sstream>

#include "infrastructure/device_map.h"

namespace autovsoc {

namespace {

std::string get_string(const JsonValue &obj, const char *key, bool required,
                       std::string *err, bool &ok)
{
    const JsonValue *v = obj.find(key);
    if (!v || v->type != JsonValue::Type::String) {
        if (required) {
            if (err) {
                *err = std::string("missing/invalid string field '") + key + "'";
            }
            ok = false;
        }
        return {};
    }
    return v->string;
}

bool parse_kind(const std::string &s, RegionKind &out)
{
    if (s == "rom") {
        out = RegionKind::Rom;
    } else if (s == "ram") {
        out = RegionKind::Ram;
    } else if (s == "mmio") {
        out = RegionKind::Mmio;
    } else if (s == "device") {
        out = RegionKind::Device;
    } else if (s == "periph") {
        out = RegionKind::Periph;
    } else {
        return false;
    }
    return true;
}

bool is_power_of_two(uint64_t v)
{
    return v != 0 && (v & (v - 1)) == 0;
}

} // namespace

bool parse_u64_value(const JsonValue *value, uint64_t &out, std::string *err)
{
    if (!value) {
        if (err) {
            *err = "missing integer value";
        }
        return false;
    }
    if (value->type == JsonValue::Type::Integer) {
        out = value->integer;
        return true;
    }
    if (value->type == JsonValue::Type::String) {
        const std::string &s = value->string;
        if (s.empty() || s[0] == '-') {
            if (err) {
                *err = "invalid unsigned integer '" + s + "'";
            }
            return false;
        }
        errno = 0;
        char *end = nullptr;
        unsigned long long v = std::strtoull(s.c_str(), &end, 0);
        if (errno == ERANGE || end == s.c_str() || *end != '\0') {
            if (err) {
                *err = "invalid integer '" + s + "'";
            }
            return false;
        }
        out = static_cast<uint64_t>(v);
        return true;
    }
    if (err) {
        *err = "expected integer or numeric string";
    }
    return false;
}

bool SocAddressMap::parse_region(const JsonValue &value, AddressRegion &out,
                                 std::string *err)
{
    if (value.type != JsonValue::Type::Object) {
        if (err) {
            *err = "region entry is not an object";
        }
        return false;
    }
    bool ok = true;
    AddressRegion r;
    r.id = get_string(value, "id", true, err, ok);
    if (!ok) {
        return false;
    }
    r.name = get_string(value, "region", false, err, ok);
    if (r.name.empty()) {
        r.name = get_string(value, "name", true, err, ok);
    }
    if (!ok) {
        return false;
    }
    uint64_t base = 0;
    uint64_t size = 0;
    if (!parse_u64_value(value.find("base"), base, err) ||
        !parse_u64_value(value.find("size"), size, err)) {
        return false;
    }
    const JsonValue *kind_v = value.find("kind");
    if (!kind_v || kind_v->type != JsonValue::Type::String ||
        !parse_kind(kind_v->string, r.kind)) {
        if (err) {
            *err = "invalid/missing region kind";
        }
        return false;
    }
    r.base = base;
    r.size = size;
    r.owner = get_string(value, "owner", true, err, ok);
    r.cpu_access = get_string(value, "cpu_access", true, err, ok);
    r.dma_access = get_string(value, "dma_access", true, err, ok);
    r.backend = get_string(value, "backend", true, err, ok);
    r.security_policy = get_string(value, "security_policy", false, err, ok);
    r.reset_policy = get_string(value, "reset_policy", false, err, ok);
    r.mapping_owner = get_string(value, "mapping_owner", false, err, ok);
    r.qemu_constant = get_string(value, "qemu_constant", false, err, ok);
    if (!ok) {
        return false;
    }
    if (r.security_policy.empty()) {
        r.security_policy = "none";
    }
    if (r.reset_policy.empty()) {
        r.reset_policy = "domain";
    }
    if (r.mapping_owner.empty()) {
        r.mapping_owner = "none";
    }
    const JsonValue *lim = value.find("backend_addr_limit");
    if (lim) {
        if (!parse_u64_value(lim, r.backend_addr_limit, err)) {
            return false;
        }
    }
    out = std::move(r);
    return true;
}

bool SocAddressMap::add_region(const AddressRegion &region, std::string *err)
{
    auto fail = [&](const std::string &msg) {
        if (err) {
            *err = msg;
        }
        return false;
    };
    if (region.id.empty() || region.name.empty()) {
        return fail("region id/name must be non-empty");
    }
    if (region.size == 0) {
        return fail("region " + region.id + ": zero size");
    }
    if (!is_power_of_two(region.size)) {
        return fail("region " + region.id + ": size must be power of two");
    }
    if ((region.base & (region.size - 1)) != 0) {
        return fail("region " + region.id + ": base not aligned to size");
    }
    if (region.base >= kAddressLimit ||
        region.size > kAddressLimit - region.base) {
        return fail("region " + region.id + ": exceeds 40-bit address space");
    }
    uint64_t end = region.base + region.size;
    if (region.backend_addr_limit != 0 && end > region.backend_addr_limit) {
        return fail("region " + region.id +
                    ": exceeds backend address limit");
    }
    if (region.backend == "qemu_ram" && end > (1ULL << 32)) {
        return fail("region " + region.id +
                    ": qemu_ram backend supports <4 GiB only");
    }
    if (region.owner == "systemc" && region.cpu_access != "none" &&
        region.mapping_owner == "none") {
        return fail("region " + region.id +
                    ": CPU-visible SystemC region requires explicit mapping owner");
    }
    if (region.owner != "qemu" && region.owner != "systemc") {
        return fail("region " + region.id + ": invalid owner");
    }
    for (const AddressRegion &r : regions_) {
        if (r.id == region.id) {
            return fail("duplicate region id " + region.id);
        }
        if (r.name == region.name) {
            return fail("duplicate region name " + region.name);
        }
        uint64_t rend = r.base + r.size;
        if (!(end <= r.base || region.base >= rend)) {
            std::ostringstream ss;
            ss << "region " << region.id << " overlaps " << r.id;
            return fail(ss.str());
        }
    }
    regions_.push_back(region);
    return true;
}

const AddressRegion *SocAddressMap::find_by_address(uint64_t addr) const
{
    for (const AddressRegion &r : regions_) {
        if (addr >= r.base && addr - r.base < r.size) {
            return &r;
        }
    }
    return nullptr;
}

const AddressRegion *SocAddressMap::find_by_id(const std::string &id) const
{
    for (const AddressRegion &r : regions_) {
        if (r.id == id) {
            return &r;
        }
    }
    return nullptr;
}

const AddressRegion *SocAddressMap::find_by_name(const std::string &name) const
{
    for (const AddressRegion &r : regions_) {
        if (r.name == name) {
            return &r;
        }
    }
    return nullptr;
}

bool SocAddressMap::validate_legacy(std::string *err) const
{
    const DeviceMapEntry *table = device_map();
    for (size_t i = 0; i < device_map_count(); i++) {
        const AddressRegion *r = find_by_address(table[i].mmio_base);
        if (!r || r->base != table[i].mmio_base ||
            r->size != table[i].mmio_size) {
            if (err) {
                *err = std::string("legacy device map mismatch for ") +
                       table[i].name;
            }
            return false;
        }
    }
    return true;
}

std::string SocAddressMap::dump() const
{
    std::ostringstream ss;
    for (const AddressRegion &r : regions_) {
        ss << r.id << " " << r.name << " base=0x" << std::hex << r.base
           << " size=0x" << r.size << std::dec << " kind=" << to_string(r.kind)
           << " owner=" << r.owner << " cpu=" << r.cpu_access
           << " dma=" << r.dma_access << " backend=" << r.backend
           << " map=" << r.mapping_owner << "\n";
    }
    return ss.str();
}

bool SocAddressMap::from_json(const JsonValue &root, SocAddressMap &out,
                              std::string *err)
{
    if (root.type != JsonValue::Type::Object) {
        if (err) {
            *err = "manifest root is not an object";
        }
        return false;
    }
    const JsonValue *schema = root.find("schema_version");
    uint64_t schema_version = 0;
    if (!parse_u64_value(schema, schema_version, err) ||
        schema_version != 1) {
        if (err && err->empty()) {
            *err = "unsupported schema_version";
        }
        return false;
    }
    const JsonValue *version = root.find("manifest_version");
    if (!version || version->type != JsonValue::Type::String ||
        version->string.empty()) {
        if (err) {
            *err = "missing manifest_version";
        }
        return false;
    }
    const JsonValue *regions = root.find("regions");
    if (!regions || regions->type != JsonValue::Type::Array) {
        if (err) {
            *err = "missing regions array";
        }
        return false;
    }
    SocAddressMap map;
    for (const JsonValue &v : regions->array) {
        AddressRegion r;
        if (!parse_region(v, r, err)) {
            return false;
        }
        if (!map.add_region(r, err)) {
            return false;
        }
    }
    out = std::move(map);
    return true;
}

bool SocAddressMap::load_manifest(const std::string &path, SocAddressMap &out,
                                  std::string *err)
{
    JsonValue root;
    std::string local_err;
    if (!load_json_file(path, root, local_err)) {
        if (err) {
            *err = local_err;
        }
        return false;
    }
    return from_json(root, out, err);
}

} // namespace autovsoc
