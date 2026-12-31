# Hybrid SoC Phase 9 — SAIL and SCP

Status: planned (gated; not authorized until Phase 7 clock/power/reset/MHU and Phase 3 fabric accepted)
Depends on: Phase 7, Phase 3, Phase 1 registries/config, Phase 0 CPU matrix (R52/M85)
Spec: spec §8.11, §8.12, §3.2, §3.4, §16 Phase 9

## Goal

Implement SAIL Safety Island and SCP System Control hardware around the existing QEMU R52/M85 CPU domains,
with deterministic DCLS/Safety Monitor/SCP control behavior and explicit CPU limitations.

## Baseline facts / ownership

- QEMU `autovsoc-v1` already instantiates 2× `cortex-r52` (safety island + GICv3) and 2× `cortex-m85`
  (SCP + Security domains, armv7m/NVIC); `cpu-probe`/`machine-init` pass on rebuilt QEMU (Phase 0).
- QEMU currently owns safety SRAM/timer/WDT, safety GICv3, SCP SRAM, mailbox (`0x1001_0000`), sysctrl
  (`0x1000_0000`), and M85 NVIC; SystemC target hardware (DCLS, Safety Monitor, SAIL/SCP controller/SRAM
  logic, MHU, clock/power/PLL/PVT) must avoid duplicate owner at same address/state. Coordinate QEMU
  sysctrl/mailbox/SRAM ownership transfer or use feature flag/owner table; CPU execution stays QEMU-owned.
- R52 QEMU model is TCG behavioral (not R5, not vendor DCLS lockstep); M85 TCG reports no-PACBTI and no cache
  model, current SRAM flat 1 MiB vs target 64+64 KiB TCM. Capability manifest must state these gaps.

## SAIL scope (reduced)

- Two logical R-profile CPU agents forming DCLS pair (existing 2×R52 QEMU cores or functional agents only if
  explicitly unavailable; never claim R52 execution unavailable without checking rebuilt QEMU).
- DCLS comparator (not vendor lockstep reproduction): two input streams, configurable compare width/points,
  match/mismatch, mismatch counter/first-fault capture, configurable interrupt/reset/safe-state reaction,
  fault injection at instruction-result/bus/peripheral event abstraction, controlled clear/ack.
- Safety Monitor: central source ID, event source/severity/time/domain/reaction, log-only/IRQ/isolation/
  subsystem reset/safe-state, fault latch/persistence policy.
- SAIL SRAM (reduced 256 KiB shared), SAIL DMAC (via fabric), CAN/Ethernet path (reduced/borrow Phase 10
  peers where shared), SPI/I2C/GPIO/Octal-SPI subset, PVT/Health-Margin events, Clock/Reset/PLL block,
  trace/triggers. Address map uses free ranges; no QEMU duplicate.
- Fault reaction policy matrix: log-only, IRQ to Safety Monitor/SCP, isolate subsystem, subsystem reset,
  safe-state; only configured domains affected.

## SCP scope (reduced)

- Existing M85 QEMU CPU domain (1 core; 64+64 KiB TCM target vs current flat SRAM gap explicitly tracked).
- SystemC MHU (4 channels each direction per domain pair), doorbell/status/ack/IRQ/reset/overflow.
- SCP SRAM (reduced 128 KiB), SPI/I2C subset, RTC/global timestamp (Phase 7 authority), boot/wakeup sequencing,
  power/clock/reset/PLL/PVT/droop sensors (Phase 7 registries/controllers).
- Minimum power domains VDD, VDD_NPU, VDD_SAIL, VDD_SCP; IP declares power/clock domain; power-off blocks new
  transactions and transitions state; retention SRAM preserved only if configured; wakeup releases selected
  domains deterministically.
- PLL states OFF/LOCKING/LOCKED/FAULT with configurable lock delay; PVT/droop threshold event model.

## Files

**Add:**
```text
include/ips/safety/dcls.h              src/ips/safety/dcls.cpp
include/ips/safety/safety_monitor.h    src/ips/safety/safety_monitor.cpp
include/ips/safety/sail_subsystem.h    src/ips/safety/sail_subsystem.cpp
include/ips/safety/safety_sram.h       src/ips/safety/safety_sram.cpp
include/ips/safety/safety_dmac.h       src/ips/safety/safety_dmac.cpp
include/ips/system/scp_subsystem.h     src/ips/system/scp_subsystem.cpp
include/ips/system/scp_sram.h          src/ips/system/scp_sram.cpp
include/ips/system/pvt_sensor.h        src/ips/system/pvt_sensor.cpp
tests/safety/test_sail.cpp
tests/system/test_scp.cpp
docs/register-maps/dcls.md, safety-monitor.md, mhu.md, scp.md
docs/ip-specs/sail.md, scp.md
```

**Modify:** `soc_config` (DCLS compare width/points, fault reaction, SCP power/PLL/PVT params), `soc_address_map`
(free ranges; resolve QEMU safety/SCP SRAM/mailbox/sysctrl ownership), `AutoVSocTop` composition, fabric master
registry (`sail_dmac` 12, `scp_dma` 13, `system_dmac` 8), Makefile/tests, docs/traceability. QEMU mailbox/
sysctrl/SRAM ownership migration as separate coordinated QEMU change if adopted.

## Tasks

1. Define DCLS comparator inputs/reaction config, fault injection, first-fault capture/clear and MMIO/API.
2. Implement Safety Monitor event/reaction matrix, latch/persistence, IRQ/reset hooks.
3. Implement SAIL SRAM/DMAC (fabric/SMMU), safety peripheral subset and sensor event hooks; PVT/health events.
4. Implement SCP MHU/endpoint/doorbell/status/ack/IRQ/overflow; SCP SRAM; boot/wakeup and power/clock/reset
   hooks using Phase 7 controllers; PLL/PVT models.
5. Connect R52/M85 CPU domains via existing QEMU NVIC/GIC/IRQ wires (no duplicate interrupt owner); check
   whether remaining QEMU sysctrl/mailbox ownership blocks integration and gate accordingly.
6. Tests and docs; explicit capability/limitation manifest for R52/M85.

## Tests

- DCLS match; mismatch/first-fault capture; configured reactions (IRQ/isolation/reset/safe-state); fault
  injection at instruction-result/bus/peripheral abstraction; clear/ack; non-target domains unaffected.
- Safety Monitor event delivery/severity/log/IRQ/persistence; reset isolation.
- MHU round-trip between APP/SCP/Security/SAIL domain pairs; doorbell/status/ack/IRQ/overflow.
- SCP power gating: OFF blocks transactions/returns explicit error; retention SRAM preserved per config; wakeup
  deterministic; PLL LOCKING/LOCKED/FAULT visibility; PVT/droop event reaction.
- SCP reset isolation; global timestamp monotonicity.
- Existing 5 standalone binaries + QEMU 37/37 pass; no duplicate owner; unsupported features explicit.

## Acceptance gate

- DCLS/Safety Monitor/fault injection/reaction tests pass; MHU/power/clock/PVT tests pass; reset isolation.
- CPU limitation manifest visible (R52/M85 TCG caveats, TCM gap, no DCLS vendor reproduction).
- Phase 9 docs/traceability updated; Phase 10/11 entry ready.

## Risks / TBDs

- QEMU owns safety/SCP SRAM/timer/WDT/mailbox/sysctrl/GIC; migration or feature-flag owner decision required
  before SystemC hardware can map those windows/state.
- Exact R52/M85 TRM/diagnostic/lockstep behavior unavailable (`TBD-TRM`); DCLS is abstract comparator, not
  silicon lockstep.
- Multi-domain execution is single QEMU process; no multi-QEMU synchronization claim.
- TCM layout (64+64 KiB) vs flat QEMU SRAM requires QEMU memory-map work; track as explicit gap.
