#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "interconnect/dma_fabric.h"

namespace autovsoc {

// Reduced PCIe root complex/controller (Phase 10, hardware-local/test-only):
// one RC, x1 default/x4 selectable, config space + BAR window, one test
// endpoint model, shared-fabric DMA (master 9 / StreamID 0x080), simplified
// MSI, protocol-level link states, reset/error injection.
class Pcie {
public:
    static constexpr uint32_t kVersion = 0x00010000;
    static constexpr uint32_t kMasterId = 9;
    static constexpr uint16_t kStreamId = 0x080;
    static constexpr uint32_t kBarBytes = 256;

    enum class LinkState { Detect, Polling, Configuration, L0, Recovery, Disabled };
    enum class ErrorCode {
        None = 0,
        BadConfig,
        LinkDown,
        BadAccess,
        DmaError,
        Timeout,
        InvalidState,
    };

    explicit Pcie(DmaFabric *fabric = nullptr);

    void set_fabric(DmaFabric *fabric) { fabric_ = fabric; }
    bool set_lanes(uint32_t lanes, std::string *err = nullptr);
    uint32_t lanes() const { return lanes_; }
    void reset();
    bool link_train(std::string *err = nullptr); // Detect->Polling->Configuration->L0
    bool inject_link_error(std::string *err = nullptr); // -> Recovery
    bool recover_link(std::string *err = nullptr);
    LinkState link_state() const { return state_; }

    // Minimal endpoint config space (vendor/device/class/command/status/BAR0).
    bool config_read(uint32_t offset, uint32_t *value) const;
    bool config_write(uint32_t offset, uint32_t value, std::string *err = nullptr);
    bool bar_write(uint32_t offset, uint32_t len, const std::vector<uint8_t> &data,
                   std::string *err = nullptr);
    bool bar_read(uint32_t offset, uint32_t len, std::vector<uint8_t> &out) const;
    uint64_t bar0_base() const { return bar0_base_; }

    bool dma_write(uint64_t dest, const std::vector<uint8_t> &data,
                   uint32_t *token = nullptr, std::string *err = nullptr);
    bool dma_read(uint64_t src, uint32_t len, std::vector<uint8_t> &out,
                  uint32_t *token = nullptr, std::string *err = nullptr);
    bool raise_msi(uint32_t vector, std::string *err = nullptr);
    uint32_t msi_status() const { return msi_status_; }
    void clear_msi(uint32_t bits = 0xffffffffu) { msi_status_ &= ~bits; }
    bool irq() const { return msi_status_ != 0; }

    uint32_t tx_dma_count() const { return tx_dma_count_; }
    uint32_t rx_dma_count() const { return rx_dma_count_; }
    ErrorCode error_code() const { return error_; }
    std::function<void(uint32_t)> on_msi;

private:
    bool fail(ErrorCode code, std::string *err, const char *msg);

    DmaFabric *fabric_;
    uint32_t lanes_ = 1;
    LinkState state_ = LinkState::Detect;
    ErrorCode error_ = ErrorCode::None;
    uint32_t config_[16] = {};
    uint64_t bar0_base_ = 0x80000000ULL;
    std::vector<uint8_t> bar_;
    uint32_t msi_status_ = 0;
    uint32_t next_token_ = 1;
    uint32_t tx_dma_count_ = 0;
    uint32_t rx_dma_count_ = 0;
};

} // namespace autovsoc
