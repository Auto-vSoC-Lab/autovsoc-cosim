#pragma once

#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace autovsoc {

struct CanFrame {
    uint32_t id = 0;
    bool extended = false;
    bool fd = false;
    std::vector<uint8_t> data;
};

class CanController;

// Abstract CAN-FD bus/peer model (Phase 10, hardware-local/test-only). No
// analog bus waveform/bit-level arbitration; frames delivered to peers in order.
class CanBus {
public:
    bool attach(CanController *node);
    void detach(CanController *node);
    void reset();
    uint32_t node_count() const { return static_cast<uint32_t>(nodes_.size()); }

private:
    friend class CanController;
    void broadcast(CanController *from, const CanFrame &frame);
    std::vector<CanController *> nodes_;
};

class CanController {
public:
    enum class ErrorCode {
        None = 0,
        BadConfig,
        BusOff,
        TxError,
        RxOverflow,
        NotAttached,
    };

    explicit CanController(uint32_t rx_queue = 8);

    bool configure_bit_timing(uint32_t nominal_kbps, uint32_t data_kbps,
                              std::string *err = nullptr);
    uint32_t nominal_kbps() const { return nominal_kbps_; }
    uint32_t data_kbps() const { return data_kbps_; }

    void attach(CanBus *bus) { bus_ = bus; }
    void add_filter(uint32_t id, uint32_t mask);
    void clear_filters();
    bool send(const CanFrame &frame, std::string *err = nullptr);
    bool receive(CanFrame &out, std::string *err = nullptr);
    void inject_tx_error(uint32_t increment = 8);
    bool bus_off_recover(std::string *err = nullptr);
    bool bus_off() const { return bus_off_; }
    uint32_t tec() const { return tec_; }
    uint32_t rec() const { return rec_; }
    uint32_t tx_frames() const { return tx_frames_; }
    uint32_t rx_frames() const { return rx_frames_; }
    uint32_t rx_overflow() const { return rx_overflow_; }
    ErrorCode error_code() const { return error_; }
    void reset();

private:
    friend class CanBus;
    bool accepts(uint32_t id) const;
    bool deliver(const CanFrame &frame);

    CanBus *bus_ = nullptr;
    uint32_t rx_queue_;
    uint32_t nominal_kbps_ = 500;
    uint32_t data_kbps_ = 2000;
    std::vector<std::pair<uint32_t, uint32_t>> filters_;
    std::deque<CanFrame> rx_;
    bool bus_off_ = false;
    uint32_t tec_ = 0;
    uint32_t rec_ = 0;
    uint32_t tx_frames_ = 0;
    uint32_t rx_frames_ = 0;
    uint32_t rx_overflow_ = 0;
    ErrorCode error_ = ErrorCode::None;
};

} // namespace autovsoc
