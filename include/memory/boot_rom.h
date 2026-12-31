#pragma once

#include "common/secure_mem.h"
#include "memory/memory_target.h"

namespace autovsoc {

// Read-only adapter view over QEMU Boot ROM backing (or a test SecureMemory).
// It owns no image copy; writes return ReadOnly without side effects.
class BootRomTarget : public MemoryTarget {
public:
    BootRomTarget(uint64_t base, uint64_t size, SecureMemory *backing);

    const char *name() const override { return "boot_rom"; }
    MemoryResult read(const MemoryRequest &request) override;
    MemoryResult write(const MemoryRequest &request) override;

private:
    uint64_t base_;
    uint64_t size_;
    SecureMemory *backing_;
};

} // namespace autovsoc
