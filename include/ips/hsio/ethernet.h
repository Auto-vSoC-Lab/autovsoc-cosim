#pragma once

#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <vector>

#include "interconnect/dma_fabric.h"
#include "ips/hsio/ptp.h"

namespace autovsoc {

struct EthernetTxDesc {
    uint64_t buffer_addr = 0;
    uint32_t length = 0;
    bool owned_by_device = true;
    bool complete = false;
    uint32_t status = 0;
};

struct EthernetRxDesc {
    uint64_t buffer_addr = 0;
    uint32_t length = 0;
    bool owned_by_device = true;
    bool complete = false;
    uint32_t status = 0;
};

// Reduced Ethernet MAC + SGMII + PTP binding (Phase 10, hardware-local/test
// only): TX/RX descriptor rings, frame-buffer DMA through shared fabric
// (master 10 / StreamID 0x090), in-memory peer callback, counters, link
// up/down, 100/1000 Mbps configuration, monotonic PTP timestamps.
class EthernetMac {
public:
    static constexpr uint32_t kVersion = 0x00010000;
    static constexpr uint16_t kMasterId = 10;
    static constexpr uint16_t kStreamId = 0x090;
    static constexpr uint32_t kMaxFrameBytes = 16384;

    enum class ErrorCode {
        None = 0,
        BadConfig,
        LinkDown,
        DmaError,
        NoDescriptor,
        FrameTooLarge,
    };

    explicit EthernetMac(DmaFabric *fabric = nullptr, PtpClock *ptp = nullptr);

    void set_fabric(DmaFabric *fabric) { fabric_ = fabric; }
    void set_ptp(PtpClock *ptp) { ptp_ = ptp; }
    bool set_speed_mbps(uint32_t speed, std::string *err = nullptr);
    uint32_t speed_mbps() const { return speed_mbps_; }
    void set_link(bool up) { link_up_ = up; }
    bool link_up() const { return link_up_; }
    void set_sgmii_up(bool up) { sgmii_up_ = up; }
    bool sgmii_up() const { return sgmii_up_; }

    void set_tx_ring(const std::vector<EthernetTxDesc> &ring) { tx_ring_ = ring; }
    void set_rx_ring(const std::vector<EthernetRxDesc> &ring) { rx_ring_ = ring; }
    std::vector<EthernetTxDesc> &tx_ring() { return tx_ring_; }
    std::vector<EthernetRxDesc> &rx_ring() { return rx_ring_; }

    bool run_tx(uint32_t *frames_sent = nullptr, std::string *err = nullptr);
    bool run_rx(const std::vector<uint8_t> &frame,
                std::string *err = nullptr);
    bool deliver_tx_to_peer(const std::vector<uint8_t> &frame);

    uint32_t tx_frames() const { return tx_frames_; }
    uint32_t rx_frames() const { return rx_frames_; }
    uint32_t tx_errors() const { return tx_errors_; }
    uint32_t rx_overflow() const { return rx_overflow_; }
    uint32_t link_down_events() const { return link_down_events_; }
    uint32_t irq_status() const { return irq_status_; }
    void set_irq_enable(uint32_t mask) { irq_enable_ = mask & 3u; }
    bool irq() const { return (irq_status_ & irq_enable_) != 0; }
    void clear_irq(uint32_t bits) { irq_status_ &= ~(bits & 3u); }
    ErrorCode error_code() const { return error_; }
    void reset();

    std::function<void(const std::vector<uint8_t> &)> on_tx;
    std::function<void()> on_irq_change;

private:
    bool fail(ErrorCode code, uint32_t irq_bits, std::string *err, const char *msg);
    bool dma_read(uint64_t addr, uint32_t len, std::vector<uint8_t> &out);
    bool dma_write(uint64_t addr, const std::vector<uint8_t> &in);

    DmaFabric *fabric_;
    PtpClock *ptp_;
    uint32_t speed_mbps_ = 1000;
    bool link_up_ = false;
    bool sgmii_up_ = false;
    std::vector<EthernetTxDesc> tx_ring_;
    std::vector<EthernetRxDesc> rx_ring_;
    ErrorCode error_ = ErrorCode::None;
    uint32_t tx_frames_ = 0;
    uint32_t rx_frames_ = 0;
    uint32_t tx_errors_ = 0;
    uint32_t rx_overflow_ = 0;
    uint32_t link_down_events_ = 0;
    uint32_t irq_enable_ = 0;
    uint32_t irq_status_ = 0;
    uint32_t tx_frame_id_ = 1;
    uint32_t rx_frame_id_ = 1;
};

} // namespace autovsoc
