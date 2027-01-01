# SCP internal specification (Phase 9, reduced)

Status: implemented/verified reduced model (2027-01-01), hardware-local/test-only.
QEMU owns the Cortex-M85 SCP CPU/NVIC/SRAM/timer/WDT/mailbox; no duplicate
guest-visible window/state.

## Scope

- `ScpSubsystem` binds Phase 7 `Mhu`, `PowerController` (`VDD_SCP`),
  `ClockController` (`scp_clk`), `PllModel`, `GlobalTimestamp` and optional
  `SafetyMonitor`; no duplicate infrastructure.
- Bounded SCP SRAM (128 KiB default), MHU messaging via Phase 7 endpoints,
  RTC from SystemC timestamp authority, boot requiring clock/power admission and
  locked PLL, power-down/wakeup transitions with explicit POWER_OFF/
  POWER_TRANSITION admission errors, retention SRAM policy check, reset
  isolation from other MHU domains.
- `PvtSensor` event input (HIGH_TEMPERATURE/DROOP/LOW_HEALTH_MARGIN) with
  thresholds, poll/clear/reset and event callback to Monitor; PLL/power reaction
  remains Phase 7 owned.

## Tests

`tests/system/test_scp.cpp` (`build/test_scp`): boot PLL gating, timestamp/RTC
monotonic, MHU send/receive through shared Phase 7 MHU, PVT events→Safety
Monitor, SRAM bounds, PowerController retention/OFF/POWER_OFF admission,
wakeup/boot, PLL fault visibility/recovery, reset isolation.

## Limits

- TCM 64+64 KiB layout vs QEMU flat SRAM remains a QEMU-side gap; QEMU SCP
  CPU/proxy/owner migration not done; no vendor M85/TRM fidelity.
