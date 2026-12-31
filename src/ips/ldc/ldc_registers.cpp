#include "ips/ldc/ldc_registers.h"

namespace autovsoc {

namespace {
const RegisterDesc kDescriptors[] = {
    {0x00, "SRC_ADDR", 0, RegisterAccess::RW, 0xffffffffu, false},
    {0x04, "DEST_ADDR", 0, RegisterAccess::RW, 0xffffffffu, false},
    {0x08, "SRC_W", 0, RegisterAccess::RW, 0xffffffffu, false},
    {0x0c, "SRC_H", 0, RegisterAccess::RW, 0xffffffffu, false},
    {0x10, "DEST_W", 0, RegisterAccess::RW, 0xffffffffu, false},
    {0x14, "DEST_H", 0, RegisterAccess::RW, 0xffffffffu, false},
    {0x18, "SRC_STRIDE", 0, RegisterAccess::RW, 0xffffffffu, false},
    {0x1c, "DEST_STRIDE", 0, RegisterAccess::RW, 0xffffffffu, false},
    {0x20, "FORMAT", 0, RegisterAccess::RW, 0xffffffffu, false},
    {0x24, "MODE", 0, RegisterAccess::RW, 0xffffffffu, false},
    {0x28, "K1", 0, RegisterAccess::RW, 0xffffffffu, false},
    {0x2c, "K2", 0, RegisterAccess::RW, 0xffffffffu, false},
    {0x30, "START", 0, RegisterAccess::WO, 0xffffffffu, true},
    {0x34, "STATUS", 0, RegisterAccess::RO, 0, false},
    {0x38, "IRQ_ENABLE", 0, RegisterAccess::RW, 0x3u, false},
    {0x3c, "IRQ_STATUS", 0, RegisterAccess::RO, 0, false},
    {0x40, "IRQ_CLEAR", 0, RegisterAccess::W1C, 0x3u, true},
};
} // namespace

const RegisterDesc *LdcRegisterBank::descriptors(size_t &count)
{
    count = sizeof(kDescriptors) / sizeof(kDescriptors[0]);
    return kDescriptors;
}

void LdcRegisterBank::reset()
{
    src_addr = 0;
    dest_addr = 0;
    src_w = 0;
    src_h = 0;
    dest_w = 0;
    dest_h = 0;
    src_stride = 0;
    dest_stride = 0;
    format = 0;
    mode = 0;
    k1 = 0;
    k2 = 0;
    status = 0;
}

uint32_t LdcRegisterBank::read(uint32_t off) const
{
    switch (off) {
    case 0x00: return src_addr;
    case 0x04: return dest_addr;
    case 0x08: return src_w;
    case 0x0c: return src_h;
    case 0x10: return dest_w;
    case 0x14: return dest_h;
    case 0x18: return src_stride;
    case 0x1c: return dest_stride;
    case 0x20: return format;
    case 0x24: return mode;
    case 0x28: return static_cast<uint32_t>(k1);
    case 0x2c: return static_cast<uint32_t>(k2);
    case 0x34: return status;
    default: return 0;
    }
}

void LdcRegisterBank::write(uint32_t off, uint32_t val)
{
    switch (off) {
    case 0x00: src_addr = val; break;
    case 0x04: dest_addr = val; break;
    case 0x08: src_w = val; break;
    case 0x0c: src_h = val; break;
    case 0x10: dest_w = val; break;
    case 0x14: dest_h = val; break;
    case 0x18: src_stride = val; break;
    case 0x1c: dest_stride = val; break;
    case 0x20: format = val; break;
    case 0x24: mode = val; break;
    case 0x28: k1 = static_cast<int32_t>(val); break;
    case 0x2c: k2 = static_cast<int32_t>(val); break;
    default: break;
    }
}

} // namespace autovsoc
