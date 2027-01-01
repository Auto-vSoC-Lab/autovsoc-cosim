#include <systemc>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "infrastructure/clock_controller.h"
#include "infrastructure/global_timestamp.h"
#include "infrastructure/pll_model.h"
#include "infrastructure/power_controller.h"
#include "ips/safety/safety_monitor.h"
#include "ips/system/mhu.h"
#include "ips/system/pvt_sensor.h"
#include "ips/system/scp_subsystem.h"

using namespace autovsoc;

static int failures = 0;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__,     \
                         #cond);                                             \
            failures++;                                                      \
        }                                                                    \
    } while (0)

static void test_scp()
{
    Mhu mhu;
    PowerController power;
    ClockController clock;
    PllModel pll(100.0);
    GlobalTimestamp ts;
    SafetyMonitor monitor;
    std::string err;
    CHECK(monitor.register_source(20, "SCP_PVT"));
    ScpSubsystem scp(&mhu, &power, &clock, &pll, &ts, &monitor);
    CHECK(scp.configure_sram(4096, &err));
    CHECK(!scp.configure_sram(0, &err));
    CHECK(!scp.configure_sram(ScpSram::kDefaultBytes + 1, &err));

    // Boot requires locked PLL and powered clock/power domains.
    CHECK(!scp.boot(&err));
    CHECK(err == "SCP_PLL_NOT_LOCKED");
    CHECK(pll.start());
    pll.advance_ns(50.0);
    CHECK(pll.state() == PllState::Locking);
    CHECK(!scp.boot(&err));
    pll.advance_ns(50.0);
    CHECK(pll.state() == PllState::Locked && scp.pll_locked());
    CHECK(scp.boot(&err));
    CHECK(scp.booted() && scp.powered());

    // Global timestamp authority (no host wall clock).
    uint64_t t0 = 0, t1 = 0;
    CHECK(scp.read_rtc(&t0));
    CHECK(scp.read_rtc(&t1) && t1 >= t0);
    CHECK(ts.capture() >= t0);

    // MHU round-trip via single Phase 7 MHU implementation.
    uint32_t v = 0;
    CHECK(mhu.send("APP", "SCP", 2, 0x77, &err));
    CHECK(scp.receive_mhu("APP", 2, &v, &err) && v == 0x77);
    CHECK(scp.send_mhu("APP", 1, 0x88, &err));
    CHECK(mhu.receive("SCP", "APP", 1, &v, &err) && v == 0x88);

    // PVT/PVT event input -> Safety Monitor, PLL remains Phase 7 owner.
    PvtSensor &pvt = scp.pvt();
    pvt.on_event = [&](PvtEvent e) {
        monitor.report_critical(20, "SCP", 555, to_string(e), &err);
    };
    CHECK(pvt.sample(60.0, 2.0, 100.0) == PvtEvent::None);
    CHECK(pvt.sample(120.0, 2.0, 100.0) == PvtEvent::HighTemperature);
    CHECK(pvt.poll() == PvtEvent::HighTemperature);
    CHECK(pvt.poll() == PvtEvent::None);
    CHECK(pvt.event_count() == 1);
    CHECK(monitor.fault_latched() && monitor.event_count() == 1);
    CHECK(monitor.log()[0].domain == "SCP" && monitor.log()[0].time_ns == 555);
    CHECK(pvt.sample(60.0, 2.0, 5.0) == PvtEvent::Droop);
    CHECK(pvt.sample(60.0, -1.0, 100.0) == PvtEvent::LowHealthMargin);
    pvt.clear();
    CHECK(pvt.poll() == PvtEvent::None);

    // SRAM bounded + retention policy through Phase 7 PowerController.
    uint8_t w[4] = { 1, 2, 3, 4 };
    uint8_t r[4] = {};
    CHECK(scp.sram().write(8, w, sizeof w));
    CHECK(scp.sram().read(8, r, sizeof r) && std::memcmp(w, r, sizeof w) == 0);
    CHECK(!scp.sram().write(4094, w, sizeof w));
    CHECK(power.configure_retention_sram("VDD_SCP", true, &err));
    CHECK(power.request_state("VDD_SCP", PowerState::Retention, &err));
    power.advance_ns(100.0);
    CHECK(power.state("VDD_SCP") == PowerState::Retention);
    CHECK(power.retention_sram_intact("VDD_SCP"));
    CHECK(scp.sram().read(8, r, sizeof r) && std::memcmp(w, r, sizeof w) == 0);
    CHECK(scp.power_down(&err));
    CHECK(power.state("VDD_SCP") == PowerState::Transition);
    CHECK(!scp.transaction_allowed(&err) &&
          err == "POWER_TRANSITION");
    power.advance_ns(100.0);
    CHECK(power.state("VDD_SCP") == PowerState::Off);
    CHECK(!scp.transaction_allowed(&err) && err == "POWER_OFF");
    CHECK(!scp.send_mhu("APP", 0, 1, &err) && err == "POWER_OFF");
    CHECK(!power.retention_sram_intact("VDD_SCP"));
    CHECK(scp.wake(&err));
    power.advance_ns(100.0);
    CHECK(power.state("VDD_SCP") == PowerState::On);
    CHECK(scp.boot(&err));

    // PLL fault visibility blocks boot; recoverable after clear/re-lock.
    pll.force_fault();
    CHECK(pll.state() == PllState::Fault && !scp.pll_locked());
    CHECK(!scp.boot(&err));
    pll.clear_fault();
    CHECK(pll.start());
    pll.advance_ns(100.0);
    CHECK(scp.boot(&err));

    // SCP reset isolation: SAIL MHU channel unaffected.
    CHECK(mhu.send("APP", "SAIL", 0, 0x99, &err));
    CHECK(scp.reset(&err));
    CHECK(!scp.booted());
    CHECK(mhu.channel_busy("APP", "SAIL", 0));
    CHECK(mhu.receive("APP", "SAIL", 0, &v, &err) && v == 0x99);
}

int sc_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    test_scp();
    if (failures) {
        std::fprintf(stderr, "SCP TESTS FAILED: %d\n", failures);
        return 1;
    }
    std::printf("ALL SCP TESTS PASSED\n");
    return 0;
}
