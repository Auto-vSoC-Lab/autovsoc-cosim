#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "interconnect/dma_attributes.h"
#include "interconnect/dma_payload.h"

namespace autovsoc {

enum class DmaCommand { Read, Write };

struct DmaRequest {
    uint64_t address = 0;
    DmaCommand command = DmaCommand::Write;
    DmaPayloadHandle payload;
    size_t payload_offset = 0;
    size_t length = 0;
    DmaAttributes attributes;
    uint64_t request_id = 0;
    uint64_t parent_request_id = 0;
};

struct DmaBurst {
    uint64_t address = 0;
    uint64_t payload_offset = 0;
    size_t length = 0;
    DmaPayloadHandle payload;
    uint64_t request_id = 0;
    uint64_t burst_id = 0;
    std::string region_id;
};

// IP-facing initiator contract; legacy IPs use LegacyDmaChannelAdapter.
class DmaInitiator {
public:
    virtual ~DmaInitiator() = default;
    virtual bool issue(const DmaRequest &request) = 0;
};

} // namespace autovsoc
