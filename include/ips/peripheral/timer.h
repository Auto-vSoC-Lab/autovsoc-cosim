#pragma once

#include <cstdint>
#include <string>

#include "infrastructure/global_timestamp.h"

namespace autovsoc {

// SystemC timer bound to the Phase 7 GlobalTimestamp authority (never host
// wall clock / duplicate time source).
class SystemTimer {
public:
    explicit SystemTimer(GlobalTimestamp *ts = nullptr);
    void set_timestamp(GlobalTimestamp *ts) { ts_ = ts; }

    bool configure(uint64_t period_ns, bool periodic = true,
                   std::string *err = nullptr);
    void start();
    void stop();
    bool running() const { return running_; }
    bool poll();
    uint64_t period_ns() const { return period_ns_; }
    uint32_t events() const { return events_; }
    void reset();

private:
    GlobalTimestamp *ts_;
    uint64_t period_ns_ = 0;
    uint64_t start_ns_ = 0;
    uint64_t next_ns_ = 0;
    bool periodic_ = true;
    bool running_ = false;
    uint32_t events_ = 0;
};

} // namespace autovsoc
