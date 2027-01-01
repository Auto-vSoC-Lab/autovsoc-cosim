#pragma once

#include <systemc>
#include <algorithm>
#include <cstdint>
#include <cstddef>

#include "common/secure_mem.h"
#include "common/ip_timing.h"

namespace autovsoc {

enum class DmaError {
    Ok,
    NullBuffer,
    RangeError,
    BusError,
    ConfigError,
    QueueFull,
    PowerOff,
    ClockOff
};

struct DmaResult {
    DmaError error = DmaError::Ok;
    uint64_t bytes = 0;          // fully completed chunks only
    sc_core::sc_time delay = sc_core::SC_ZERO_TIME;
    bool ok() const
    {
        return error == DmaError::Ok;
    }
};

// Checked chunked DMA over the SecureMemory abstraction. IP-specific
// buffer/dimension validation stays in the IP.
class DmaChannel {
public:
    DmaChannel(SecureMemory *mem = nullptr, uint32_t chunk = 4096,
               const TimingParams *timing = nullptr)
        : mem_(mem), chunk_(chunk ? chunk : 4096), timing_(timing)
    {
    }

    void set_memory(SecureMemory *mem)
    {
        mem_ = mem;
    }

    void set_chunk(uint32_t chunk)
    {
        chunk_ = chunk ? chunk : 4096;
    }

    void set_timing(const TimingParams *timing)
    {
        timing_ = timing;
    }

    DmaResult read(uint32_t addr, void *buf, size_t len)
    {
        return xfer(addr, buf, len, false);
    }

    DmaResult write(uint32_t addr, const void *buf, size_t len)
    {
        return xfer(addr, const_cast<void *>(buf), len, true);
    }

    // Subtraction-based range validation in the 32-bit guest address space.
    // Avoids overflow-prone addr + len arithmetic for large lengths (e.g.
    // SIZE_MAX/UINT64_MAX).
    static bool range_ok(uint64_t addr, uint64_t len)
    {
        constexpr uint64_t kLimit = 0x100000000ULL;
        if (addr >= kLimit) {
            return false;
        }
        if (len > kLimit - addr) {
            return false;
        }
        return true;
    }

private:
    DmaResult xfer(uint32_t addr, void *buf, size_t len, bool is_write)
    {
        DmaResult r;
        if (len == 0) {
            return r;
        }
        if (!mem_) {
            r.error = DmaError::ConfigError;
            return r;
        }
        if (!buf) {
            r.error = DmaError::NullBuffer;
            return r;
        }
        if (!range_ok(addr, len)) {
            r.error = DmaError::RangeError;
            return r;
        }
        uint8_t *p = static_cast<uint8_t *>(buf);
        uint64_t off = addr;
        size_t remaining = len;
        while (remaining) {
            size_t n = std::min(remaining, static_cast<size_t>(chunk_));
            const bool ok = is_write ? mem_->write(static_cast<uint32_t>(off),
                                                   p, n)
                                     : mem_->read(static_cast<uint32_t>(off),
                                                  p, n);
            if (!ok) {
                r.error = DmaError::BusError;
                return r;
            }
            p += n;
            off += n;
            remaining -= n;
            r.bytes += n;
        }
        if (timing_) {
            r.delay = dma_delay(len, *timing_);
        }
        return r;
    }

    SecureMemory *mem_;
    uint32_t chunk_;
    const TimingParams *timing_;
};

} // namespace autovsoc
