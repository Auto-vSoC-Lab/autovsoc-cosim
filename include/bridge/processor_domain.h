#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace autovsoc {

enum class ProcessorBackend { Qemu, Iss, FunctionalAgent };

struct ProcessorDomainDescriptor {
    std::string domain;
    ProcessorBackend backend = ProcessorBackend::Qemu;
    std::string arch;
    std::string model;
    uint32_t cores = 0;
    uint64_t reset_vector = 0;
    std::vector<std::string> capabilities;
    std::vector<std::string> limitations;
};

class ProcessorDomainRegistry {
public:
    ProcessorDomainRegistry();
    const std::vector<ProcessorDomainDescriptor> &domains() const
    {
        return domains_;
    }
    const ProcessorDomainDescriptor *find(const std::string &domain) const;
    bool control_supported() const
    {
        return false;
    }

private:
    std::vector<ProcessorDomainDescriptor> domains_;
};

} // namespace autovsoc
