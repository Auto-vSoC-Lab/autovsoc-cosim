# SAIL internal specification (Phase 9, reduced)

Status: implemented/verified reduced model (2027-01-01), hardware-local/test-only.
QEMU remains owner of 2× Cortex-R52 safety domains, safety GIC/SRAM/timer/WDT.

## Scope

- `Dcls` Level 1 functional comparator over synthetic input streams: width/points
  validation, mismatch/first-fault capture for instruction-result/bus/peripheral
  abstractions, reactions (log/IRQ/isolate/reset/safe-state), clear/ack.
  Level 2 real CPU observation is gated `UNSUPPORTED`; achieved level = 1.
- `SafetyMonitor`: registered source IDs, severity/reaction policy, bounded log/
  overflow, fault persistence, IRQ latch, reaction callback, ack/reset.
- `SafetySram`: bounded 256 KiB default shared SRAM with bounds/reset/retention
  metadata.
- `SafetyDmac`: wrapper over Phase 7 `SystemDmac` (no duplicate DMAC), logical
  master 12 / StreamID 0x060 via shared fabric.
- `SailAbstractPeer`: abstract CAN/Ethernet transport with link up/down,
  loopback/peer receive, counters; independent of Phase 10.
- `SailSubsystem`: binds Phase 7 MHU/Power/Monitor, boot/power-off/wake/reset,
  DCLS→Monitor reaction wiring.

## Tests

`tests/safety/test_sail.cpp` (`build/test_sail`): DCLS masking/match/mismatch/
first-fault/reaction matrix/point bounds/Level-2 unsupported; Safety Monitor
source/policy/log/overflow/IRQ/ack; SRAM bounds/reset; SAIL subsystem
boot/power/wake/reset/MHU round-trip/abstract peer/DCLS→monitor; SafetyDmac
fabric transfer.

## Limits

- No R52 lockstep/diagnostic/vendor DCLS fidelity; Level 2 unsupported until a
  validated QEMU CPU observation interface exists. No exact TRM dependency
  ordering; no QEMU-visible SAIL aperture/migration yet.
