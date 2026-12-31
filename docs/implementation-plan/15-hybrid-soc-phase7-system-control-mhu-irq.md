# Hybrid SoC Phase 7 — System Control, Clock/Reset/Power, MHU and IRQ

Status: planned (gated; not authorized until Phase 1 accepted and Phase 2/3 interfaces stable)
Depends on: Phase 1 registries, Phase 2 MemoryService/address map, Phase 3/4 fabric/SMMU for admission hooks
Spec: spec §8.8, §8.12, §9, §16 Phase 7

## Goal

Provide authoritative SystemC system control for clock/reset/power domains, global timestamp, MHU and IRQ
routing, with QEMU owning CPU architectural execution and GIC/NVIC first, and no duplicate owner for QEMU-native
sysctrl/mailbox/GIC state.

## Baseline constraints

- Current QEMU owns `autovsoc-sysctrl` (`0x1000_0000`, power-model legacy/strict), `autovsoc-mailbox`
  (`0x1001_0000`), GICv3 (AP `0x1100_0000`, safety `0x1300_0000`), ARMv7M NVIC/SCP/Security IRQs, and
  generic timers. SystemC has `ResetController` (legacy online 1..6) and 8 Remote-Port IRQ wires.
- Target SystemC system controller/clock/reset/power/MHU/global timestamp/IRQ router must not create a second
  owner at the same QEMU address/state; migration of sysctrl/mailbox requires coordinated QEMU removal or a
  feature-flag owner selection.
- QEMU GIC remains owner for Phase 7; SystemC IRQ router drives QEMU IRQ inputs through an adapter; one GIC
  owner per CPU domain. SystemC GIC requires later validated interrupt injection and is not started here.

## Scope

- Clock domains: 9 domains (spec §9.1, MODEL DEFAULTS): app_clk, video_clk, npu_clk, disp_clk, safety_clk,
  scp_clk, sec_clk, noc_clk, ddr_clk; clock controller state (on/off/change pending), frequency change only at
  documented safe boundary (idle/transaction boundary), admission/blocking rules for clock-off; per-IP domain
  association. No pin-level clock gating claims.
- Reset domains: POR, APP, VIDEO, NPU, SECURITY, SAIL, SCP, HSIO, DDR per spec §9.2; ordered reset contract:
  assert → increment generation → reject/block new requests → cancel uncommitted → preserve committed writes →
  clear volatile regs/IRQ per IP → zeroize security keys where required → restore clock/power defaults →
  release only after dependencies ready → emit reset trace. Legacy device reset IDs 1..6 stay exact.
- Power domains: VDD, VDD_NPU, VDD_SAIL, VDD_SCP; states ON/RETENTION/OFF/TRANSITION/FAULT; transition table,
  retention SRAM policy, wakeup sources, transition latency (MODEL DEFAULT), behavior of MMIO/DMA while off
  (explicit error/`POWER_OFF`, never silent success), illegal-access fault/IRQ.
- PLL states OFF/LOCKING/LOCKED/FAULT with configurable lock delay; PVT/droop event model (shared with Safety
  Monitor/SCP later); boot sequence configurable (spec §9.4), no fixed vendor ordering claim.
- MHU: 4 channels each direction per domain pair (reduced), endpoint, doorbell, channel status/ack, IRQ, reset
  domain, overflow/backpressure; QEMU mailbox current owner transition decided via owner table.
- Global timestamp: 64-bit monotonic counter/compare/capture shared by SystemC; one authoritative time source
  (SystemC sim time); PTP/CPU timers align through explicit interfaces; never use host wall clock.
- IRQ router: source registry (source ID, target domain, vector, level/edge, latch/W1C, reset, security routing);
  map existing 8 wires unchanged; add new sources without new QEMU wires unless coordinated QEMU change.
- System DMAC reduced 4 channels (configurable 8): source/dest/size/control/status/IRQ; memory/peripheral; no
  scatter-gather initially; StreamID; abort/reset/partial completion; transfers via fabric (Phase 3).
- Debug/trace: CoreSight-like trace sources/funnel/sink/timestamp/trigger/overflow; bounded sink, overflow
  counter; no secret payload.

## Files

**Add:**
```text
include/infrastructure/clock_controller.h      src/infrastructure/clock_controller.cpp
include/infrastructure/reset_domain.h          src/infrastructure/reset_domain.cpp
include/infrastructure/power_controller.h      src/infrastructure/power_controller.cpp
include/infrastructure/pll_model.h             src/infrastructure/pll_model.cpp
include/infrastructure/global_timestamp.h      src/infrastructure/global_timestamp.cpp
include/infrastructure/boot_controller.h       src/infrastructure/boot_controller.cpp
include/ips/system/mhu.h                       src/ips/system/mhu.cpp
include/ips/system/system_dmac.h               src/ips/system/system_dmac.cpp
tests/system/test_system_control.cpp
docs/architecture/system-control.md
```

**Modify:** Phase 1 `soc_config`/registries, fabric/SMMU admission hooks for power/clock state, Phase 2/3/4
top composition, `Makefile`, docs/traceability. Coordinate QEMU sysctrl/mailbox/GIC owner transition as separate
QEMU-fork change when moving beyond QEMU-owned baseline.

## Tests

- Reset: independent APP/SAIL/SEC/SCP reset leaves other domains running; generation cancellation/no stale
  IRQ; reset ordering trace; DDR reset preserves DRAM bytes; security reset zeroizes keys.
- Power: OFF blocks transactions/returns explicit `POWER_OFF`; RETENTION preserves configured SRAM; wakeup
  releases selected domains deterministically; illegal access fault/IRQ.
- Clock/PLL: LOCKING→LOCKED timing; frequency change only at safe boundary; clock-off defers/blocks work.
- MHU round-trip between domains; doorbell/status/ack/IRQ/overflow; reset isolation.
- IRQ router: source→domain/vector mapping, level/edge, latch/W1C, legacy 8 wires unchanged; QEMU GIC receives
  expected interrupts (QEMU qtests).
- System DMAC channels: transfer via fabric, abort/reset/partial completion, StreamID passed, error propagation.
- Global timestamp monotonic/capture/compare; no host wall-clock dependency.

## Acceptance gate

- Reset isolation, MHU round-trip, power-off admission, clock/PLL lock visibility, IRQ routing tests pass;
  legacy 5 binaries + QEMU 37/37 pass.
- Exactly one owner per sysctrl/mailbox/GIC/IRQ state documented in ownership matrix; no duplicate state.
- Phase 7 docs/traceability updated; Phase 8/9/10 entry criteria met.

## Risks / TBDs

- QEMU sysctrl/mailbox/GIC ownership overlap; migration requires coordinated QEMU patches/tests; dual owner
  prohibited.
- Exact vendor reset/power/clock dependency ordering is `TBD-TRM`; boot sequence must stay configurable.
- Multi-domain synchronization: all CPUs are in one QEMU process; do not claim multi-QEMU time coordination.
