#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <memory>

#include "common/secure_mem.h"
#include "interconnect/dma_fabric.h"

namespace autovsoc {

// SecureMemory adapter for migrated IPs: submits each read/write through the
// shared 9-stage SystemC DmaFabric. While the SystemC SMMU block has not been
// touched by the guest, the legacy QEMU route is preserved for ABI regression.
class FabricSecureMemory : public SecureMemory {
public:
    FabricSecureMemory() = default;
    FabricSecureMemory(DmaFabric *fabric, SecureMemory *legacy,
                       DmaAttributes attrs, const bool *smmu_active)
        : fabric_(fabric),
          legacy_(legacy),
          attrs_(attrs),
          smmu_active_(smmu_active)
    {
    }

    void set_fabric(DmaFabric *fabric) { fabric_ = fabric; }
    void set_legacy(SecureMemory *legacy) { legacy_ = legacy; }
    void set_attrs(const DmaAttributes &attrs) { attrs_ = attrs; }
    void set_active_flag(const bool *active) { smmu_active_ = active; }

    bool read(uint32_t addr, void *buf, size_t len) override
    {
        if (!smmu_active_ || !*smmu_active_) {
            return legacy_ && legacy_->read(addr, buf, len);
        }
        return xfer(addr, buf, len, false);
    }

    bool write(uint32_t addr, const void *buf, size_t len) override
    {
        if (!smmu_active_ || !*smmu_active_) {
            return legacy_ && legacy_->write(addr, buf, len);
        }
        return xfer(addr, const_cast<void *>(buf), len, true);
    }

private:
    bool xfer(uint32_t addr, void *buf, size_t len, bool is_write)
    {
        if (len == 0) {
            return true;
        }
        if (!fabric_ || buf == nullptr) {
            return false;
        }
        DmaPayloadHandle payload =
            std::make_shared<DmaPayload>(len, uint8_t{0});
        if (is_write) {
            std::memcpy(payload->data(), buf, len);
        }
        DmaRequest req;
        req.command = is_write ? DmaCommand::Write : DmaCommand::Read;
        req.address = addr;
        req.length = len;
        req.payload = payload;
        req.payload_offset = 0;
        req.request_id = next_id_++;
        req.attributes = attrs_;
        req.attributes.access_type = is_write ? DmaAccessType::Write
                                              : DmaAccessType::Read;
        DmaFabricResult res = fabric_->submit(req);
        if (!res.ok() || res.bytes_completed != len) {
            return false;
        }
        if (!is_write) {
            std::memcpy(buf, payload->data(), len);
        }
        return true;
    }

    DmaFabric *fabric_ = nullptr;
    SecureMemory *legacy_ = nullptr;
    DmaAttributes attrs_;
    const bool *smmu_active_ = nullptr;
    uint32_t next_id_ = 1;
};

} // namespace autovsoc
