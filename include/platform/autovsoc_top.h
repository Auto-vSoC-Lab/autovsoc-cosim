#pragma once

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
#include "infrastructure/soc_config.h"
#include "memory/memory_service.h"

namespace autovsoc {

// Composition root for the validated static platform model. It owns only
// configuration/registries; legacy Remote-Port bridge objects stay in
// cosim_top for Phase 1 ABI preservation.
class AutoVSocTop {
public:
    SocConfig config;
    SocAddressMap address_map;
    DeviceRegistry devices;
    ClockDomainRegistry clocks;
    PowerDomainRegistry powers;
    IrqRouter irqs;
    IrqAggregator irq_aggregator;
    ProxyManifest proxies;
    ProcessorDomainRegistry processors;
    ControlClient control;
    ResetController reset;
    MemoryService memory_service;

    bool initialize(const std::string &config_path, const std::string &map_path,
                    const std::string &ip_manifest_path,
                    std::string *err = nullptr);
    bool initialize_defaults(std::string *err = nullptr);
    std::string dump() const;
    bool validate(std::string *err = nullptr) const;
};

} // namespace autovsoc
