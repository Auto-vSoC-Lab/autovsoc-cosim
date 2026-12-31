#pragma once
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <vector>

namespace autovsoc {

// Abstract guest-memory access used by the SystemC secure engines. The QEMU
// bridge implements this over the remote-port / TLM memory interface; the
// standalone testbench uses SimpleMemory.
class SecureMemory {
public:
    virtual ~SecureMemory() = default;
    virtual bool read(uint32_t addr, void *buf, size_t len) = 0;
    virtual bool write(uint32_t addr, const void *buf, size_t len) = 0;
};

class SimpleMemory : public SecureMemory {
public:
    SimpleMemory(uint32_t base, size_t size)
        : base_(base), data_(size, 0) {}

    bool read(uint32_t addr, void *buf, size_t len) override
    {
        if (!contains(addr, len)) {
            return false;
        }
        memcpy(buf, data_.data() + (addr - base_), len);
        return true;
    }

    bool write(uint32_t addr, const void *buf, size_t len) override
    {
        if (!contains(addr, len)) {
            return false;
        }
        memcpy(data_.data() + (addr - base_), buf, len);
        return true;
    }

    uint8_t *ptr(uint32_t addr) { return data_.data() + (addr - base_); }

private:
    bool contains(uint32_t addr, size_t len) const
    {
        uint64_t a = addr;
        uint64_t end = a + len;

        return a >= base_ && end <= (uint64_t)base_ + data_.size();
    }

    uint32_t base_;
    std::vector<uint8_t> data_;
};

} // namespace autovsoc
