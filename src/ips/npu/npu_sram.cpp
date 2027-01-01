#include "ips/npu/npu_sram.h"

#include <cstring>

namespace autovsoc {

NpuSram::NpuSram(uint32_t size_bytes) : bytes_(size_bytes, 0)
{
}

bool NpuSram::write(uint32_t offset, const void *data, size_t len)
{
    if (!data || offset > bytes_.size() || len > bytes_.size() - offset) {
        return false;
    }
    std::memcpy(bytes_.data() + offset, data, len);
    return true;
}

bool NpuSram::read(uint32_t offset, void *data, size_t len) const
{
    if (!data || offset > bytes_.size() || len > bytes_.size() - offset) {
        return false;
    }
    std::memcpy(data, bytes_.data() + offset, len);
    return true;
}

void NpuSram::clear()
{
    std::fill(bytes_.begin(), bytes_.end(), uint8_t{0});
}

} // namespace autovsoc
