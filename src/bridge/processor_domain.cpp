#include "bridge/processor_domain.h"

namespace autovsoc {

ProcessorDomainRegistry::ProcessorDomainRegistry()
{
    domains_.push_back({
        "app", ProcessorBackend::Qemu, "armv8-a", "cortex-a720ae", 2,
        0x00000000ULL,
        {"GICv3", "SVE128", "PMUv3p5"},
        {"TCG behavioral", "IDs hardcoded", "SCTLR_EL3 copied from A710",
         "PMUv3p5 vs PMUv3p7", "no DSU/CMN", "no hardware cache/coherency model"},
    });
    domains_.push_back({
        "sail", ProcessorBackend::Qemu, "armv8-r", "cortex-r52", 2,
        0x00000000ULL,
        {"GICv3", "TCG"},
        {"fork-specific R52 model", "TCG behavioral", "no DCLS/lockstep hardware"},
    });
    domains_.push_back({
        "security", ProcessorBackend::Qemu, "armv8.1-m", "cortex-m85", 1,
        0x00000000ULL,
        {"ARMv7M", "NVIC"},
        {"TCG behavioral", "no PACBTI", "caches not implemented",
         "flat 1 MiB SRAM vs 64+64 KiB TCM"},
    });
    domains_.push_back({
        "scp", ProcessorBackend::Qemu, "armv8.1-m", "cortex-m85", 1,
        0x00000000ULL,
        {"ARMv7M", "NVIC"},
        {"TCG behavioral", "no PACBTI", "caches not implemented",
         "flat 1 MiB SRAM vs 64+64 KiB TCM"},
    });
}

const ProcessorDomainDescriptor *
ProcessorDomainRegistry::find(const std::string &domain) const
{
    for (const ProcessorDomainDescriptor &d : domains_) {
        if (d.domain == domain) {
            return &d;
        }
    }
    return nullptr;
}

} // namespace autovsoc
