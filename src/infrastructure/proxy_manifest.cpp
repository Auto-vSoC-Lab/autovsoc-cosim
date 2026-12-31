#include "infrastructure/proxy_manifest.h"

#include <sstream>

#include "infrastructure/mini_json.h"

namespace autovsoc {

namespace {

std::string get_str(const JsonValue &obj, const char *key, bool required,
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

} // namespace

bool ProxyManifest::add_entry(const ProxyManifestEntry &entry,
                              const SocAddressMap &map, std::string *err)
{
    auto fail = [&](const std::string &msg) {
        if (err) {
            *err = msg;
        }
        return false;
    };
    if (entry.group_id < 100 || entry.group_id > 199) {
        return fail("proxy group_id outside 100..199");
    }
    if (entry.rp_device_id < 100 || entry.rp_device_id > 199) {
        return fail("rp_device_id outside 100..199");
    }
    if (entry.name.empty() || entry.region_id.empty() ||
        entry.owner.empty() || entry.qtest_group.empty()) {
        return fail("proxy entry missing required field");
    }
    if (!map.find_by_id(entry.region_id)) {
        return fail("proxy entry references unknown region_id " +
                    entry.region_id);
    }
    for (const ProxyManifestEntry &e : entries_) {
        if (e.group_id == entry.group_id) {
            return fail("duplicate proxy group_id " +
                        std::to_string(entry.group_id));
        }
        if (e.rp_device_id == entry.rp_device_id) {
            return fail("duplicate rp_device_id " +
                        std::to_string(entry.rp_device_id));
        }
        if (e.name == entry.name || e.region_id == entry.region_id) {
            return fail("duplicate proxy name/region " + entry.name);
        }
    }
    entries_.push_back(entry);
    return true;
}

bool ProxyManifest::load(const std::string &path, const SocAddressMap &map,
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
    if (root.type != JsonValue::Type::Object) {
        if (err) {
            *err = "proxy manifest root is not an object";
        }
        return false;
    }
    const JsonValue *quality = root.find("groups");
    if (!quality || quality->type != JsonValue::Type::Array) {
        if (err) {
            *err = "proxy manifest missing groups array";
        }
        return false;
    }
    ProxyManifest out;
    for (const JsonValue &v : quality->array) {
        if (v.type != JsonValue::Type::Object) {
            if (err) {
                *err = "proxy group is not an object";
            }
            return false;
        }
        if (v.find("mmio_base") || v.find("mmio_size")) {
            if (err) {
                *err = "ip_manifest entry must reference region_id, not mmio_base/mmio_size";
            }
            return false;
        }
        ProxyManifestEntry e;
        const JsonValue *gid = v.find("group_id");
        const JsonValue *rpid = v.find("rp_device_id");
        uint64_t g = 0, r = 0;
        if (!parse_u64_value(gid, g, err) || !parse_u64_value(rpid, r, err)) {
            return false;
        }
        e.group_id = static_cast<uint32_t>(g);
        e.rp_device_id = static_cast<uint32_t>(r);
        bool ok = true;
        e.name = get_str(v, "name", true, err, ok);
        e.region_id = get_str(v, "region_id", true, err, ok);
        e.owner = get_str(v, "owner", true, err, ok);
        e.reset_domain = get_str(v, "reset_domain", false, err, ok);
        e.qtest_group = get_str(v, "qtest_group", true, err, ok);
        const JsonValue *irqid = v.find("irq_aggregator_id");
        if (irqid) {
            uint64_t x = 0;
            if (!parse_u64_value(irqid, x, err)) {
                return false;
            }
            e.irq_aggregator_id = static_cast<uint32_t>(x);
        }
        if (!ok || !out.add_entry(e, map, err)) {
            return false;
        }
    }
    entries_ = std::move(out.entries_);
    return true;
}

const ProxyManifestEntry *ProxyManifest::find(uint32_t group_id) const
{
    for (const ProxyManifestEntry &e : entries_) {
        if (e.group_id == group_id) {
            return &e;
        }
    }
    return nullptr;
}

std::string ProxyManifest::dump() const
{
    std::ostringstream ss;
    for (const ProxyManifestEntry &e : entries_) {
        ss << e.group_id << " " << e.name << " rp_dev=" << e.rp_device_id
           << " region=" << e.region_id << " owner=" << e.owner
           << " qtest=" << e.qtest_group << "\n";
    }
    return ss.str();
}

} // namespace autovsoc
