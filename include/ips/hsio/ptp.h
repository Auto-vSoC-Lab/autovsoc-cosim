#pragma once

#include <cstdint>
#include <map>
#include <vector>

#include "infrastructure/global_timestamp.h"

namespace autovsoc {

// PTP timestamp association (Phase 10): uses Phase 7 GlobalTimestamp authority
// only; no host wall clock. Associates TX/RX frame IDs with monotonic times.
class PtpClock {
public:
    explicit PtpClock(GlobalTimestamp *ts = nullptr);

    void set_timestamp_source(GlobalTimestamp *ts) { ts_ = ts; }
    uint64_t capture_tx(uint32_t frame_id);
    uint64_t capture_rx(uint32_t frame_id);
    bool tx_time(uint32_t frame_id, uint64_t *ns) const;
    bool rx_time(uint32_t frame_id, uint64_t *ns) const;
    void set_compare(uint64_t ns);
    bool compare_reached() const;
    void reset();

private:
    GlobalTimestamp *ts_;
    std::map<uint32_t, uint64_t> tx_;
    std::map<uint32_t, uint64_t> rx_;
    uint64_t compare_ = UINT64_MAX;
};

} // namespace autovsoc
