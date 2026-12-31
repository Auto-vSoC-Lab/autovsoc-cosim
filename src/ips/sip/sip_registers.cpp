#include "ips/sip/sip_registers.h"

namespace autovsoc {

namespace {
const RegisterDesc kDescriptors[] = {
    {0x00, "VERSION", 0x00010000u, RegisterAccess::RO, 0, false},
    {0x04, "CAPABILITY", 0, RegisterAccess::RO, 0, false},
    {0x08, "CONTROL", 0, RegisterAccess::RW, 0xffffffffu, true},
    {0x0c, "STATUS", 0, RegisterAccess::RO, 0, false},
    {0x10, "COMMAND", 0, RegisterAccess::WO_R, 0xffffffffu, true},
    {0x14, "SRC_ADDR", 0, RegisterAccess::RW, 0xffffffffu, false},
    {0x18, "DEST_ADDR", 0, RegisterAccess::RW, 0xffffffffu, false},
    {0x1c, "LENGTH", 0, RegisterAccess::RW, 0xffffffffu, false},
    {0x20, "KEY_SLOT", 0, RegisterAccess::RW, 0xffffffffu, false},
    {0x24, "ALGORITHM", 0, RegisterAccess::RW, 0xffffffffu, false},
    {0x28, "RESULT_STATUS", 0, RegisterAccess::RO, 0, false},
    {0x2c, "IRQ_STATUS", 0, RegisterAccess::RO, 0, false},
    {0x30, "IRQ_ENABLE", 0, RegisterAccess::RW, 0x7u, false},
    {0x34, "IRQ_CLEAR", 0, RegisterAccess::W1C, 0x7u, true},
    {0x38, "SECURITY_EVENT", 0, RegisterAccess::RO, 0, false},
};
} // namespace

const RegisterDesc *SipRegisterBank::descriptors(size_t &count)
{
    count = sizeof(kDescriptors) / sizeof(kDescriptors[0]);
    return kDescriptors;
}

void SipRegisterBank::reset()
{
    control = 0;
    status = 0;
    command = 0;
    source_addr = 0;
    dest_addr = 0;
    length = 0;
    key_slot = 0;
    algorithm = 0;
    result_status = 0;
}

uint32_t SipRegisterBank::read(uint32_t off) const
{
    switch (off) {
    case 0x00: return kVersion;
    case 0x08: return control;
    case 0x0c: return status;
    case 0x10: return command;
    case 0x14: return source_addr;
    case 0x18: return dest_addr;
    case 0x1c: return length;
    case 0x20: return key_slot;
    case 0x24: return algorithm;
    case 0x28: return result_status;
    default: return 0;
    }
}

void SipRegisterBank::write(uint32_t off, uint32_t val)
{
    switch (off) {
    case 0x14: source_addr = val; break;
    case 0x18: dest_addr = val; break;
    case 0x1c: length = val; break;
    case 0x20: key_slot = val; break;
    case 0x24: algorithm = val; break;
    default: break;
    }
}

} // namespace autovsoc
