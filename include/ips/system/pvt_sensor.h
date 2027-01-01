#pragma once

#include <cstdint>
#include <functional>

namespace autovsoc {

enum class PvtEvent : uint32_t {
    None = 0,
    HighTemperature = 1,
    Droop = 2,
    LowHealthMargin = 3,
};

inline const char *to_string(PvtEvent e)
{
    switch (e) {
    case PvtEvent::None: return "NONE";
    case PvtEvent::HighTemperature: return "HIGH_TEMPERATURE";
    case PvtEvent::Droop: return "DROOP";
    case PvtEvent::LowHealthMargin: return "LOW_HEALTH_MARGIN";
    }
    return "UNKNOWN";
}

// PVT/health-margin/droop sensor event source (Phase 9). PLL/power reaction
// remains owned by Phase 7 controllers; this is only an event input.
class PvtSensor {
public:
    PvtSensor(double max_temp_c = 105.0, double min_health_margin = 0.0,
              double min_droop_margin_mv = 20.0);

    PvtEvent sample(double temp_c, double health_margin,
                    double droop_margin_mv = 100.0);
    PvtEvent poll();
    void clear();
    void reset();

    uint32_t event_count() const { return event_count_; }
    PvtEvent last_event() const { return last_event_; }
    double last_temp_c() const { return temp_c_; }
    double last_health_margin() const { return health_margin_; }
    double last_droop_margin_mv() const { return droop_margin_mv_; }
    std::function<void(PvtEvent)> on_event;

private:
    double max_temp_c_;
    double min_health_margin_;
    double min_droop_margin_mv_;
    PvtEvent pending_ = PvtEvent::None;
    PvtEvent last_event_ = PvtEvent::None;
    double temp_c_ = 0.0;
    double health_margin_ = 0.0;
    double droop_margin_mv_ = 0.0;
    uint32_t event_count_ = 0;
};

} // namespace autovsoc
