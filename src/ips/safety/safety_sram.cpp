#include "ips/safety/safety_sram.h"

#include <cstring>

namespace autovsoc {

SafetySram::SafetySram(uint32_t bytes)
    : bytes_(bytes ? bytes : kDefaultBytes, 0)
{
}

bool SafetySram::read(uint32_t addr, void *buf, size_t len) const
{
    if (!buf || addr > bytes_.size() || len > bytes_.size() - addr) {
        return false;
    }
    std::memcpy(buf, bytes_.data() + addr, len);
    return true;
}

bool SafetySram::write(uint32_t addr, const void *buf, size_t len)
{
    if (!buf || addr > bytes_.size() || len > bytes_.size() - addr) {
        return false;
    }
    std::memcpy(bytes_.data() + addr, buf, len);
    return true;
}

void SafetySram::reset()
{
    std::fill(bytes_.begin(), bytes_.end(), uint8_t{0});
}

} // namespace autovsoc
