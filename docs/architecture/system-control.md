# System control infrastructure (Phase 7)

Status: reduced SystemC core implemented and tested (2027-01-01); single owner for
modeled clock/reset/power/PLL/MHU/IRQ/timestamp/System-DMAC state. QEMU remains
owner of `autovsoc-sysctrl` (`0x1000_0000`), `autovsoc-mailbox` (`0x1001_0000`),
GICv3/NVIC/generic timers and legacy dev90 reset while these SystemC models are
hardware-local/test-only (no duplicate aperture/state). Moving a QEMU window/state
requires a coordinated QEMU-fork patch + qtest; QWP-3 remains unimplemented so
`ControlClient` execution/reset actions return explicit `UNSUPPORTED`.

## Implemented single-owner blocks

| Block | Source | Contract / tests |
|---|---|---|
| PLL | `infrastructure/pll_model.*` | OFF/LOCKING/LOCKED/FAULT, configurable lock delay, frequency change re-locks, explicit fault/clear. |
| Clock controller | `infrastructure/clock_controller.*` | 9 domains (app/video/npu/disp/safety/scp/sec/noc/ddr); ON/OFF/ChangePending; PLL-lock gate for enable; clock-off only at idle safe boundary (busy returns deferral error); frequency changes apply only when idle; IP/master domain bindings and explicit `CLOCK_OFF` admission. |
| Reset-domain controller | `infrastructure/reset_domain.*` | 9 domains; ordered trace phases ASSERT → GENERATION_BUMP → BLOCK_NEW → CANCEL_UNCOMMITTED → PRESERVE_COMMITTED → CLEAR_VOLATILE_IRQ → ZEROIZE_KEYS → RESTORE_CLOCK_POWER → RELEASE; generation bump, admission blocking (`RESET_BLOCKED`), independent domains, dependency-gated release, ResetAssert/ResetComplete trace. Legacy `ResetController` dev 1..6 mapping unchanged. |
| Power controller | `infrastructure/power_controller.*` | VDD/VDD_NPU/VDD_SAIL/VDD_SCP; explicit TRANSITION state with model latency; ON/RETENTION/OFF/FAULT; `POWER_OFF`/`POWER_TRANSITION`/`POWER_RETENTION` explicit admission denial; retention SRAM preserve config; deterministic wakeup; illegal-access fault + IRQ status/W1C; `SystemDmaAdmission` fabric stage-2 hook returning `DmaError::PowerOff`/`ClockOff`. |
| Global timestamp | `infrastructure/global_timestamp.*` | 64-bit monotonic ns derived only from SystemC `sc_time_stamp()` (never host wall clock); capture, 64-bit compare latch/poll, reset. QEMU CPU timers remain QEMU-owned; no synchronized global CPU/SystemC clock claim. |
| Boot sequence | `infrastructure/boot_controller.*` | Configurable named steps with dependencies/actions; deterministic topological run; missing dependency, cycle and action failure explicit (no fake success). |
| MHU | `ips/system/mhu.h/.cpp` | 4 channels per direction among APP/SCP/SEC/SAIL; doorbell/status/ack/IRQ; backpressure/overflow explicit (`MHU_BACKPRESSURE`); per-domain reset isolation. |
| IRQ router | `infrastructure/irq_router.*` | Legacy 8 sources/vectors unchanged; source→domain/vector validation; level/edge, latch/W1C runtime line state; security-routed metadata; `IrqAggregator` legacy 8-wire mapping unchanged and new wires remain gated on QWP-2. |
| System DMAC | `ips/system/system_dmac.*` | 4 channels (configurable up to 8), memory-to-memory via shared `DmaFabric` (9-stage pipeline), StreamID propagation, explicit source/destination error + partial `bytes_completed`/`bursts_completed`, abort/reset, IRQ status/W1C; no scatter-gather initially. |

## Ownership / boundary notes

- QEMU GIC/NVIC remains interrupt owner; SystemC IRQ router drives legacy dev500
  wires through the existing aggregator path; new guest-deliverable wires await QWP-2.
- QEMU sysctrl/mailbox/GIC windows are not duplicated in `soc_address_map`; Phase 7
  models are library/test-level until a coordinated owner migration is approved.
- Power state is never inferred from QEMU HALT/RESET; `PowerController` owns modeled
  power transitions and retention validity.
- Cross-boundary event ordering follows `qemu-systemc-time-sync.md` (independent
  QEMU/SystemC time domains, no host wall clock).

## Tests

`tests/system/test_system_control.cpp` (`build/test_system_control`): PLL lock/fault;
clock off/admission/PLL gate/busy defer/ChangePending/idle frequency update;
ordered reset phases/isolation/generation/dependency release; power transitions,
retention SRAM policy, wakeup, fault/IRQ, fabric admission `PowerOff`/`ClockOff`;
boot ordering/cycle/missing/failure; MHU round-trip/backpressure/ack/IRQ/reset
isolation; IRQ level/edge/latch/W1C and legacy 8-wire mapping; timestamp monotonic/
compare from SystemC time; System DMAC transfer via fabric/IRQ/abort/error/reset.
