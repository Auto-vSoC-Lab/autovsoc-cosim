#include "ips/system/pvt_sensor.h"

namespace autovsoc {

PvtSensor::PvtSensor(double max_temp_c, double min_health_margin,
                     double min_droop_margin_mv)
    : max_temp_c_(max_temp_c),
      min_health_margin_(min_health_margin),
      min_droop_margin_mv_(min_droop_margin_mv)
{
}

PvtEvent PvtSensor::sample(double temp_c, double health_margin,
                           double droop_margin_mv)
{
    temp_c_ = temp_c;
    health_margin_ = health_margin;
    droop_margin_mv_ = droop_margin_mv;
    PvtEvent ev = PvtEvent::None;
    if (temp_c > max_temp_c_) {
        ev = PvtEvent::HighTemperature;
    } else if (droop_margin_mv < min_droop_margin_mv_) {
        ev = PvtEvent::Droop;
    } else if (health_margin < min_health_margin_) {
        ev = PvtEvent::LowHealthMargin;
    }
    if (ev != PvtEvent::None) {
        pending_ = ev;
        last_event_ = ev;
        event_count_++;
        if (on_event) {
            on_event(ev);
        }
    }
    return ev;
}

PvtEvent PvtSensor::poll()
{
    PvtEvent e = pending_;
    pending_ = PvtEvent::None;
    return e;
}

void PvtSensor::clear()
{
    pending_ = PvtEvent::None;
}

void PvtSensor::reset()
{
    pending_ = PvtEvent::None;
    last_event_ = PvtEvent::None;
    temp_c_ = health_margin_ = droop_margin_mv_ = 0.0;
    event_count_ = 0;
}

} // namespace autovsoc
