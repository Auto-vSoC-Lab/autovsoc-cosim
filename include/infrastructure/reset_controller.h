#pragma once

#include <cstdint>
#include <functional>
#include <map>

namespace autovsoc {

enum class ResetDomain {
    Por, App, Video, Npu, Security, Sail, Scp, Hsio, Ddr
};

inline const char *reset_domain_name(ResetDomain d)
{
    switch (d) {
    case ResetDomain::Por: return "POR";
    case ResetDomain::App: return "APP";
    case ResetDomain::Video: return "VIDEO";
    case ResetDomain::Npu: return "NPU";
    case ResetDomain::Security: return "SECURITY";
    case ResetDomain::Sail: return "SAIL";
    case ResetDomain::Scp: return "SCP";
    case ResetDomain::Hsio: return "HSIO";
    case ResetDomain::Ddr: return "DDR";
    }
    return "UNKNOWN";
}

// Maps QEMU module device ids 1..6 to registered reset callbacks. Active-high
// reset method matches the QEMU RP_DEV_CTRL write notification path.
class ResetController {
public:
    using ResetFn = std::function<void()>;

    void register_device(uint32_t id, ResetFn fn);
    bool reset_module(uint32_t id);
    void register_domain(ResetDomain domain, ResetFn fn);
    bool reset_domain(ResetDomain domain);

    void set_on_reset(std::function<void(uint32_t)> cb);

private:
    std::map<uint32_t, ResetFn> devices_;
    std::map<ResetDomain, ResetFn> domains_;
    std::function<void(uint32_t)> on_reset_;
};

} // namespace autovsoc
