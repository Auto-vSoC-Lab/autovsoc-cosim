#pragma once

#include <cstdint>
#include <memory>
#include <vector>

namespace autovsoc {

using DmaPayload = std::vector<uint8_t>;
using DmaPayloadHandle = std::shared_ptr<DmaPayload>;

} // namespace autovsoc
