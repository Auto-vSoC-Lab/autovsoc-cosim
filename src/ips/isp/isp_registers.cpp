#include "ips/isp/isp_registers.h"

namespace autovsoc {

namespace {
const RegisterDesc kDescriptors[] = {
    {0x00, "SRC_ADDR", 0, RegisterAccess::RW, 0xffffffffu, false},
    {0x04, "DEST_ADDR", 0, RegisterAccess::RW, 0xffffffffu, false},
    {0x08, "SRC_W", 0, RegisterAccess::RW, 0xffffffffu, false},
    {0x0c, "SRC_H", 0, RegisterAccess::RW, 0xffffffffu, false},
    {0x10, "SRC_STRIDE", 0, RegisterAccess::RW, 0xffffffffu, false},
    {0x14, "DEST_STRIDE", 0, RegisterAccess::RW, 0xffffffffu, false},
    {0x18, "SRC_FORMAT", 0, RegisterAccess::RW, 0xffffffffu, false},
    {0x1c, "DEST_FORMAT", 0, RegisterAccess::RW, 0xffffffffu, false},
    {0x20, "CONFIG", 0, RegisterAccess::RW, 0xffffffffu, false},
    {0x24, "START", 0, RegisterAccess::WO, 0xffffffffu, true},
    {0x28, "STATUS", 0, RegisterAccess::RO, 0, false},
    {0x2c, "IRQ_ENABLE", 0, RegisterAccess::RW, 0x3u, false},
    {0x30, "IRQ_STATUS", 0, RegisterAccess::RO, 0, false},
    {0x34, "IRQ_CLEAR", 0, RegisterAccess::W1C, 0x3u, true},
};
} // namespace

const RegisterDesc *IspRegisterBank::descriptors(size_t &count)
{
    count = sizeof(kDescriptors) / sizeof(kDescriptors[0]);
    return kDescriptors;
}

void IspRegisterBank::reset()
{
    src_addr = 0;
    dest_addr = 0;
    src_w = 0;
    src_h = 0;
    src_stride = 0;
    dest_stride = 0;
    src_format = 0;
    dest_format = 0;
    config = 0;
    status = 0;
}

uint32_t IspRegisterBank::read(uint32_t off) const
{
    switch (off) {
    case 0x00: return src_addr;
    case 0x04: return dest_addr;
    case 0x08: return src_w;
    case 0x0c: return src_h;
    case 0x10: return src_stride;
    case 0x14: return dest_stride;
    case 0x18: return src_format;
    case 0x1c: return dest_format;
    case 0x20: return config;
    case 0x28: return status;
    default: return 0;
    }
}

void IspRegisterBank::write(uint32_t off, uint32_t val)
{
    switch (off) {
    case 0x00: src_addr = val; break;
    case 0x04: dest_addr = val; break;
    case 0x08: src_w = val; break;
    case 0x0c: src_h = val; break;
    case 0x10: src_stride = val; break;
    case 0x14: dest_stride = val; break;
    case 0x18: src_format = val; break;
    case 0x1c: dest_format = val; break;
    case 0x20: config = val; break;
    default: break;
    }
}

} // namespace autovsoc
