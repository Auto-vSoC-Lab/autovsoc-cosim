#include "infrastructure/soc_config_loader.h"

#include <sstream>

#include "infrastructure/mini_json.h"
#include "infrastructure/soc_address_map.h"

namespace autovsoc {

namespace {

bool get_u64_opt(const JsonValue &obj, const char *key, uint64_t &out,
                 std::string *err)
{
    const JsonValue *v = obj.find(key);
    if (!v) {
        return true;
    }
    return parse_u64_value(v, out, err);
}

bool reject_unknown(const JsonValue &obj,
                    const std::vector<const char *> &allowed,
                    std::string *err, const char *where)
{
    if (obj.type != JsonValue::Type::Object) {
        if (err) {
            *err = std::string(where) + " must be an object";
        }
        return false;
    }
    for (const auto &kv : obj.object) {
        bool found = false;
        for (const char *a : allowed) {
            if (kv.first == a) {
                found = true;
                break;
            }
        }
        if (!found) {
            if (err) {
                *err = std::string(where) + ": unknown key '" + kv.first + "'";
            }
            return false;
        }
    }
    return true;
}

} // namespace

bool validate_soc_config(const SocConfig &c, std::string *err)
{
    auto fail = [&](const std::string &msg) {
        if (err) {
            *err = msg;
        }
        return false;
    };
    if (c.platform_preset.empty()) {
        return fail("platform_preset must be non-empty");
    }
    if (c.cache_visibility_mode != "simulation" &&
        c.cache_visibility_mode != "hardware_oriented") {
        return fail("invalid cache_visibility_mode");
    }
    if (c.dma_chunk == 0 || c.dma_chunk > SocConfig::kHardMaxDmaChunk) {
        return fail("dma_chunk out of range");
    }
    if (c.isp_max_dim == 0 || c.isp_max_dim > SocConfig::kHardMaxDim ||
        c.isp_max_stride == 0 || c.isp_max_stride > SocConfig::kHardMaxStride ||
        c.isp_max_frame_bytes == 0 ||
        c.isp_max_frame_bytes > SocConfig::kHardMaxFrameBytes ||
        c.isp_max_pixels == 0 || c.isp_max_pixels > SocConfig::kHardMaxPixels) {
        return fail("ISP limits out of range");
    }
    if (c.ldc_max_dim == 0 || c.ldc_max_dim > SocConfig::kHardMaxDim ||
        c.ldc_max_stride == 0 || c.ldc_max_stride > SocConfig::kHardMaxStride ||
        c.ldc_max_frame_bytes == 0 ||
        c.ldc_max_frame_bytes > SocConfig::kHardMaxFrameBytes) {
        return fail("LDC limits out of range");
    }
    if (c.sip_max_buf == 0 || c.sip_max_buf > SocConfig::kHardMaxSipBuf) {
        return fail("sip_max_buf out of range");
    }
    if (c.dram_controller_count == 0) {
        return fail("dram.controller_count must be >= 1");
    }
    if (c.dram_bytes == 0 || (c.dram_bytes & 0xfffULL) != 0 ||
        c.dram_bytes > (1ULL << 32)) {
        return fail("dram_bytes must be a 4 KiB aligned value <= 4 GiB");
    }
    if (c.fabric_max_burst_bytes == 0 ||
        c.fabric_max_burst_bytes > 4096 ||
        c.fabric_max_outstanding == 0 || c.fabric_max_outstanding > 16 ||
        c.fabric_queue_depth == 0 || c.fabric_queue_depth > 4096) {
        return fail("fabric limits out of range");
    }
    if (c.fabric_arbiter != "wrr" && c.fabric_arbiter != "rr") {
        return fail("fabric.arbiter must be wrr or rr");
    }
    if (c.smmu_page_size != 4096) {
        return fail("smmu.page_size must be 4096");
    }
    if (c.video_camera_inputs == 0 || c.video_camera_inputs > 4 ||
        c.video_max_width == 0 || c.video_max_height == 0) {
        return fail("video config invalid");
    }
    if (c.npu_lanes == 0 || c.npu_lanes > 16 ||
        c.npu_local_sram_bytes == 0 ||
        c.npu_local_sram_bytes > (16u << 20)) {
        return fail("npu config invalid");
    }
    return true;
}

bool load_soc_config(const std::string &path, SocConfig &out, std::string *err)
{
    JsonValue root;
    std::string local_err;
    if (!load_json_file(path, root, local_err)) {
        if (err) {
            *err = local_err;
        }
        return false;
    }
    if (!reject_unknown(
            root,
            {"schema_version", "platform_preset", "profile",
             "cache_visibility_mode", "dma_chunk", "isp_max_dim",
             "isp_max_stride", "isp_max_frame_bytes", "isp_max_pixels",
             "ldc_max_dim", "ldc_max_stride", "ldc_max_frame_bytes",
             "sip_max_buf", "memory", "fabric", "smmu", "video", "npu",
             "trace"},
            err, "config root")) {
        return false;
    }
    SocConfig c;
    uint64_t u = 0;
    if (get_u64_opt(root, "schema_version", u, err) && root.find("schema_version") &&
        u != 1) {
        if (err) {
            *err = "unsupported config schema_version";
        }
        return false;
    }
    if (err && !err->empty()) {
        return false;
    }
    const JsonValue *preset = root.find("platform_preset");
    if (preset) {
        if (preset->type != JsonValue::Type::String || preset->string.empty()) {
            if (err) {
                *err = "invalid platform_preset";
            }
            return false;
        }
        c.platform_preset = preset->string;
    }
    const JsonValue *profile = root.find("profile");
    if (profile) {
        if (profile->type != JsonValue::Type::String) {
            if (err) {
                *err = "invalid profile";
            }
            return false;
        }
        if (profile->string == "functional" ||
            profile->string == "fast_virtual_platform") {
            c.profile = SimProfile::Functional;
        } else if (profile->string == "timed") {
            c.profile = SimProfile::Timed;
        } else {
            if (err) {
                *err = "unsupported profile '" + profile->string + "'";
            }
            return false;
        }
    }
    const JsonValue *cache = root.find("cache_visibility_mode");
    if (cache) {
        if (cache->type != JsonValue::Type::String) {
            if (err) {
                *err = "invalid cache_visibility_mode";
            }
            return false;
        }
        c.cache_visibility_mode = cache->string;
    }
    if (!get_u64_opt(root, "dma_chunk", u, err)) return false;
    if (root.find("dma_chunk")) c.dma_chunk = static_cast<uint32_t>(u);
    if (!get_u64_opt(root, "isp_max_dim", u, err)) return false;
    if (root.find("isp_max_dim")) c.isp_max_dim = static_cast<uint32_t>(u);
    if (!get_u64_opt(root, "isp_max_stride", u, err)) return false;
    if (root.find("isp_max_stride")) c.isp_max_stride = static_cast<uint32_t>(u);
    if (!get_u64_opt(root, "isp_max_frame_bytes", u, err)) return false;
    if (root.find("isp_max_frame_bytes")) c.isp_max_frame_bytes = u;
    if (!get_u64_opt(root, "isp_max_pixels", u, err)) return false;
    if (root.find("isp_max_pixels")) c.isp_max_pixels = u;
    if (!get_u64_opt(root, "ldc_max_dim", u, err)) return false;
    if (root.find("ldc_max_dim")) c.ldc_max_dim = static_cast<uint32_t>(u);
    if (!get_u64_opt(root, "ldc_max_stride", u, err)) return false;
    if (root.find("ldc_max_stride")) c.ldc_max_stride = static_cast<uint32_t>(u);
    if (!get_u64_opt(root, "ldc_max_frame_bytes", u, err)) return false;
    if (root.find("ldc_max_frame_bytes")) c.ldc_max_frame_bytes = u;
    if (!get_u64_opt(root, "sip_max_buf", u, err)) return false;
    if (root.find("sip_max_buf")) c.sip_max_buf = static_cast<uint32_t>(u);

    const JsonValue *mem = root.find("memory");
    if (mem) {
        if (!reject_unknown(*mem, {"dram_bytes", "controller_count"}, err,
                            "memory")) {
            return false;
        }
        if (!get_u64_opt(*mem, "dram_bytes", u, err)) return false;
        if (mem->find("dram_bytes")) c.dram_bytes = u;
        if (!get_u64_opt(*mem, "controller_count", u, err)) return false;
        if (mem->find("controller_count")) {
            c.dram_controller_count = static_cast<uint32_t>(u);
        }
    }
    const JsonValue *fab = root.find("fabric");
    if (fab) {
        if (!reject_unknown(*fab,
                            {"max_burst_bytes", "max_outstanding", "queue_depth",
                             "arbiter"},
                            err, "fabric")) {
            return false;
        }
        if (!get_u64_opt(*fab, "max_burst_bytes", u, err)) return false;
        if (fab->find("max_burst_bytes")) c.fabric_max_burst_bytes = static_cast<uint32_t>(u);
        if (!get_u64_opt(*fab, "max_outstanding", u, err)) return false;
        if (fab->find("max_outstanding")) c.fabric_max_outstanding = static_cast<uint32_t>(u);
        if (!get_u64_opt(*fab, "queue_depth", u, err)) return false;
        if (fab->find("queue_depth")) c.fabric_queue_depth = static_cast<uint32_t>(u);
        const JsonValue *arb = fab->find("arbiter");
        if (arb) {
            if (arb->type != JsonValue::Type::String) {
                if (err) *err = "fabric.arbiter must be a string";
                return false;
            }
            c.fabric_arbiter = arb->string;
        }
    }
    const JsonValue *smmu = root.find("smmu");
    if (smmu) {
        if (!reject_unknown(*smmu, {"page_size"}, err, "smmu")) return false;
        if (!get_u64_opt(*smmu, "page_size", u, err)) return false;
        if (smmu->find("page_size")) c.smmu_page_size = static_cast<uint32_t>(u);
    }
    const JsonValue *video = root.find("video");
    if (video) {
        if (!reject_unknown(*video,
                            {"camera_inputs", "max_width", "max_height"}, err,
                            "video")) {
            return false;
        }
        if (!get_u64_opt(*video, "camera_inputs", u, err)) return false;
        if (video->find("camera_inputs")) c.video_camera_inputs = static_cast<uint32_t>(u);
        if (!get_u64_opt(*video, "max_width", u, err)) return false;
        if (video->find("max_width")) c.video_max_width = static_cast<uint32_t>(u);
        if (!get_u64_opt(*video, "max_height", u, err)) return false;
        if (video->find("max_height")) c.video_max_height = static_cast<uint32_t>(u);
    }
    const JsonValue *npu = root.find("npu");
    if (npu) {
        if (!reject_unknown(*npu, {"lanes", "local_sram_bytes"}, err, "npu")) {
            return false;
        }
        if (!get_u64_opt(*npu, "lanes", u, err)) return false;
        if (npu->find("lanes")) c.npu_lanes = static_cast<uint32_t>(u);
        if (!get_u64_opt(*npu, "local_sram_bytes", u, err)) return false;
        if (npu->find("local_sram_bytes")) c.npu_local_sram_bytes = static_cast<uint32_t>(u);
    }
    const JsonValue *trace = root.find("trace");
    if (trace) {
        if (!reject_unknown(*trace, {"enabled"}, err, "trace")) return false;
        const JsonValue *en = trace->find("enabled");
        if (en) {
            if (en->type != JsonValue::Type::Bool) {
                if (err) *err = "trace.enabled must be bool";
                return false;
            }
            c.trace_enabled = en->boolean;
        }
    }
    if (!validate_soc_config(c, err)) {
        return false;
    }
    out = c;
    return true;
}

std::string dump_soc_config(const SocConfig &c)
{
    std::ostringstream ss;
    ss << "platform_preset=" << c.platform_preset << "\n"
       << "profile="
       << (c.profile == SimProfile::Timed ? "timed" : "functional") << "\n"
       << "cache_visibility_mode=" << c.cache_visibility_mode << "\n"
       << "dma_chunk=" << c.dma_chunk << "\n"
       << "dram_bytes=0x" << std::hex << c.dram_bytes << std::dec << "\n"
       << "dram_controller_count=" << c.dram_controller_count << "\n"
       << "fabric_max_burst_bytes=" << c.fabric_max_burst_bytes << "\n"
       << "fabric_max_outstanding=" << c.fabric_max_outstanding << "\n"
       << "fabric_queue_depth=" << c.fabric_queue_depth << "\n"
       << "fabric_arbiter=" << c.fabric_arbiter << "\n"
       << "smmu_page_size=" << c.smmu_page_size << "\n"
       << "video_camera_inputs=" << c.video_camera_inputs << "\n"
       << "video_max_width=" << c.video_max_width << "\n"
       << "video_max_height=" << c.video_max_height << "\n"
       << "npu_lanes=" << c.npu_lanes << "\n"
       << "npu_local_sram_bytes=" << c.npu_local_sram_bytes << "\n";
    return ss.str();
}

} // namespace autovsoc
