# SCP register map (Phase 9, hardware-local/test-only)

Not a QEMU-visible ABI; test aperture `scp_sc` (`0x22c00000`) is unmapped;
QEMU owns the Cortex-M85 SCP domain, SCP SRAM, timers/WDT and NVIC.
`ScpSubsystem` binds Phase 7 infrastructure: 128 KiB default bounded SRAM,
MHU endpoint `SCP`, PowerController domain `VDD_SCP`, ClockController domain
`scp_clk`, PllModel lock visibility, GlobalTimestamp RTC authority, SafetyMonitor
for PVT events; no duplicate MHU/PLL/timestamp implementation. Boot requires
clock/power admission and locked PLL; OFF/TRANSITION return explicit
POWER_OFF/POWER_TRANSITION; wake uses deterministic Phase 7 transitions;
reset clears SCP SRAM/PVT/MHU endpoint without affecting other domains.
PVT sensor event input: HIGH_TEMPERATURE / DROOP / LOW_HEALTH_MARGIN thresholds
with poll/clear and event callback.
