# Hybrid SoC Phase 9 — SAIL and SCP

Status: implemented and verified reduced hardware-local/test-only models (2027-01-01; `build/test_sail`, `build/test_scp`, `docs/ip-specs/{sail,scp}.md`; DCLS Level 2 gated; QEMU R52/M85/SRAM/GIC/NVIC owners unchanged)
Depends on: Phase 7 infrastructure, Phase 3 fabric, Phase 1 registries/config, Phase 5.5 bootable slice gate,
Phase 0 CPU matrix (R52/M85); not Phase 10
Spec: spec §8.11, §8.12, §3.2, §3.4, §16 Phase 9

## Goal

Implement SAIL Safety Island and SCP System Control hardware around the existing QEMU R52/M85 CPU domains,
with deterministic DCLS/Safety Monitor/SCP control behavior and explicit CPU limitations.

## Review corrections (plan review 2026-12-31)

- **Use Phase 7 infrastructure, do not duplicate it:** Phase 7 owns MHU, clock, reset, PLL, IRQ router, global
  timestamp and system DMAC. Phase 9 defines only SAIL/SCP-specific blocks (DCLS, Safety Monitor, SAIL/SCP
  SRAM/DMAC/peripheral subset, SCP endpoint wrappers, PVT/droop sensor event sources) and binds to Phase 7
  controllers/services; remove any duplicate MHU/PLL/clock/reset implementation from Phase 9 files/tests.
  Phase 7's MHU channels are used for APP↔SCP/Security/SAIL messaging; Phase 9 tests its endpoints through
  Phase 7 MHU.
- **DCLS two explicit acceptance levels:**
  - **Level 1 (functional comparator):** deterministic comparator unit/integration over synthetic input
    streams — match/mismatch/first-fault capture/reaction/ack; this is an abstract comparator, not silicon
    lockstep and not real R52 instruction-stream comparison.
  - **Level 2 (real CPU execution domain integration):** observe/compare execution from the existing 2×
    `cortex-r52` QEMU domains through a defined, validated QEMU-side observation/injection interface (or
    documented bus/peripheral-event abstraction). If that QEMU interface is not implemented/validated, Level 2
    remains explicitly gated/unsupported and no claim of CPU lockstep or real instruction-result comparison
    may be made. Record achieved level in capability manifest and test report.
- **CAN/Ethernet abstract peer:** SAIL CAN/Ethernet uses an abstract in-model peer/loopback or a transport
  interface contract; it must not depend on Phase 10 implementation ordering. Phase 10 may later supply a
  concrete peer over the same interface; no reverse dependency (Phase 10 is not blocked on Phase 9 and Phase 9
  is not blocked on Phase 10).
- **Ownership/QEMU gates:** QEMU remains owner of safety/SCP CPU execution, SRAM backing, timers/WDT/GIC/NVIC,
  sysctrl/mailbox unless explicitly migrated by coordinated QEMU change. New SAIL/SCP SystemC windows use free
  apertures or test-only/gated mappings consistent with the memory matrix and proxy contract; no duplicate
  owner. CPU reset/release/power control uses the Phase 1 control-client / Phase 7 endpoint, returning explicit
  `UNSUPPORTED` if no QEMU endpoint exists.
- **Phase 5.5 gate:** Phase 9 starts only after the bootable slice and Phase 7/3 acceptance; TCM 64+64 KiB
  layout remains an explicit QEMU-side gap until resolved.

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

- Two logical R-profile CPU agents forming DCLS pair; DCLS Level 1 is the functional comparator over synthetic
  streams, DCLS Level 2 binds to the existing 2× R52 QEMU execution domains only through a validated observation
  interface (otherwise explicitly gated/unsupported; never claim R52 lockstep/vendor DCLS).
- DCLS comparator (not vendor lockstep reproduction): two input streams, configurable compare width/points,
  match/mismatch, mismatch counter/first-fault capture, configurable interrupt/reset/safe-state reaction,
  fault injection at instruction-result/bus/peripheral event abstraction, controlled clear/ack.
- Safety Monitor: central source ID, event source/severity/time/domain/reaction, log-only/IRQ/isolation/
  subsystem reset/safe-state, fault latch/persistence policy.
- SAIL SRAM (reduced 256 KiB shared), SAIL DMAC (via fabric), CAN/Ethernet path using an abstract peer/
  transport interface (no dependency on Phase 10), SPI/I2C/GPIO/Octal-SPI subset, PVT/Health-Margin event
  sources; clock/reset/PLL/timestamp/IRQ/MHU services come from Phase 7 (no duplicate block). Address map uses
  free ranges or gated test apertures; no QEMU duplicate.
- Fault reaction policy matrix: log-only, IRQ to Safety Monitor/SCP, isolate subsystem, subsystem reset,
  safe-state; only configured domains affected.

## SCP scope (reduced)

- Existing M85 QEMU CPU domain (1 core; 64+64 KiB TCM target vs current flat SRAM gap explicitly tracked).
- SCP MHU endpoints (doorbell/status/ack/IRQ/reset/overflow) bind to the single Phase 7 MHU implementation.
- SCP SRAM (reduced 128 KiB), SPI/I2C subset, RTC using Phase 7 global timestamp authority, boot/wakeup
  sequencing using Phase 7 power/clock/reset controllers.
- Minimum power domains VDD, VDD_NPU, VDD_SAIL, VDD_SCP and PLL/PVT/droop behavior come from Phase 7; Phase 9
  supplies only SAIL/SCP domain configuration and PVT/droop sensor event inputs; power-off blocks new
  transactions, retention SRAM preserved only if configured, wakeup releases selected domains deterministically.
- PLL states OFF/LOCKING/LOCKED/FAULT and lock delay are Phase 7 behavior; Phase 9 tests SCP-visible results.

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
include/ips/system/pvt_sensor.h        src/ips/system/pvt_sensor.cpp  # sensor event input; PLL/power in Phase 7
tests/safety/test_sail.cpp
tests/system/test_scp.cpp
docs/register-maps/dcls.md, safety-monitor.md, scp.md   # MHU register map owned by Phase 7
docs/ip-specs/sail.md, scp.md
```

**Modify:** `soc_config` (DCLS compare width/points, fault reaction, SCP domain config), `soc_address_map`
(free ranges; resolve QEMU safety/SCP SRAM/mailbox/sysctrl ownership), `AutoVSocTop` composition, fabric master
registry (`sail_dmac` 12, `scp_dma` 13, `system_dmac` 8 — system DMAC owned by Phase 7), Makefile/tests,
docs/traceability. QEMU mailbox/sysctrl/SRAM ownership migration as separate coordinated QEMU change if adopted.
Do not add a system DMAC implementation for `system_dmac 8`; reference Phase 7's system DMAC.

## Tasks

1. Define DCLS Level 1 comparator inputs/reaction config, fault injection, first-fault capture/clear and MMIO/API;
   define Level 2 real-CPU observation interface/status and gate it on QEMU support.
2. Implement Safety Monitor event/reaction matrix, latch/persistence, IRQ/reset hooks.
3. Implement SAIL SRAM/DMAC (fabric/SMMU), safety peripheral subset, abstract CAN/Ethernet peer, sensor event
   hooks; PVT/health events use Phase 7 services.
4. Bind SCP MHU endpoints (doorbell/status/ack/IRQ/overflow) to Phase 7 MHU; implement SCP SRAM and boot/wakeup
   hooks using Phase 7 power/clock/reset controllers; add only PVT sensor event inputs.
5. Connect R52/M85 CPU domains via existing QEMU NVIC/GIC/IRQ wires (no duplicate interrupt owner); check
   whether remaining QEMU sysctrl/mailbox ownership blocks integration and gate accordingly.
6. Tests and docs; explicit capability/limitation manifest for R52/M85 and DCLS achieved level.

## Tests

- DCLS Level 1: match; mismatch/first-fault capture; configured reactions (IRQ/isolation/reset/safe-state); fault
  injection at instruction-result/bus/peripheral abstraction; clear/ack; non-target domains unaffected.
- DCLS Level 2: if QEMU observation interface exists, test real R52-domain observation/fault injection; if
  not, verify explicit `UNSUPPORTED`/gated status and no lockstep claim.
- Safety Monitor event delivery/severity/log/IRQ/persistence; reset isolation.
- MHU round-trip between APP/SCP/Security/SAIL domain pairs through the single Phase 7 MHU; doorbell/status/ack/
  IRQ/overflow; no duplicate MHU implementation in Phase 9.
- SCP power gating via Phase 7 controllers: OFF blocks transactions/returns explicit error; retention SRAM
  preserved per config; wakeup deterministic; PLL LOCKING/LOCKED/FAULT visibility; PVT/droop event reaction.
- CAN/Ethernet abstract peer works without Phase 10 present (no reverse dependency).
- SCP reset isolation; global timestamp monotonicity (Phase 7 authority).
- Existing 5 standalone binaries + QEMU 37/37 pass; no duplicate owner; unsupported features explicit.

## Acceptance gate

- DCLS Level 1 and Safety Monitor/fault injection/reaction tests pass; DCLS Level 2 status explicit (tested if
  QEMU interface exists, otherwise gated/unsupported); Phase 7 MHU/power/clock/PVT integration tests pass;
  reset isolation.
- CPU limitation manifest visible (R52/M85 TCG caveats, TCM gap, no DCLS vendor reproduction, achieved DCLS
  level, single Phase 7 infrastructure owner).
- Phase 9 docs/traceability updated; Phase 10/11 entry ready.

## Risks / TBDs

- QEMU owns safety/SCP SRAM/timer/WDT/mailbox/sysctrl/GIC; migration or feature-flag owner decision required
  before SystemC hardware can map those windows/state.
- Exact R52/M85 TRM/diagnostic/lockstep behavior unavailable (`TBD-TRM`); DCLS is abstract comparator, not
  silicon lockstep.
- Multi-domain execution is single QEMU process; no multi-QEMU synchronization claim.
- TCM layout (64+64 KiB) vs flat QEMU SRAM requires QEMU memory-map work; track as explicit gap.
- DCLS Level 2 requires a validated QEMU-side CPU observation interface; without it remain at Level 1 with
  explicit disclosure (no instruction-stream lockstep claim).
- Do not duplicate Phase 7 MHU/clock/reset/PLL/system DMAC; Phase 10 not required for SAIL CAN/Ethernet abstract
  peer.
