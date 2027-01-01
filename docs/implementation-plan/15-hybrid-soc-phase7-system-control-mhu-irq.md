# Hybrid SoC Phase 7 — System Control, Clock/Reset/Power, MHU and IRQ

Status: implemented and verified reduced SystemC core (2027-01-01; `build/test_system_control`, `docs/architecture/system-control.md`; QEMU sysctrl/mailbox/GIC owners unchanged; hardware-local/test-only)
Depends on: Phase 1 registries, Phase 2 MemoryService/address map, Phase 3/4 fabric/SMMU for admission hooks,
Phase 5.5 bootable slice gate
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

## Review corrections (plan review 2026-12-31)

- **Single owner for MHU/clock/reset/PLL/IRQ/timestamp:** Phase 7 is the sole SystemC owner of these
  infrastructure blocks and their state/registries; Phase 9 (SAIL/SCP) and Phase 10 peripherals consume these
  Phase 7 services and must not define duplicate clock/reset/PLL/MHU/timestamp/IRQ implementations. Phase 9
  defines only SAIL/SCP-specific wrappers/endpoints and PVT/droop inputs; Phase 10 uses Phase 7 reset/clock/
  timestamp and Phase 3 fabric. Record the single owner per block in the ownership matrix.
- **QEMU-native owner decision:** QEMU currently owns sysctrl `0x1000_0000`, mailbox `0x1001_0000`, GICv3,
  NVIC and generic timers. Phase 7 introduces SystemC infrastructure on free/test-only apertures first or behind
  explicit owner selection; moving QEMU-owned windows/state requires a coordinated QEMU-fork patch + qtests.
  No dual owner at the same address/state; QEMU GIC remains interrupt owner in Phase 7 and SystemC IRQ router
  drives it through the approved aggregator.
- **SystemC → QEMU CPU execution-state/reset control; power-domain ownership separate:** implement the
  Phase 1 control-client contract (`20-hybrid-soc-integration-contracts.md` §1.5) only for QEMU CPU
  execution/reset actions (`RESET_ASSERT/RELEASE`, `HALT`, `STOP`, `DEBUG_SNAPSHOT`). SystemC
  `PowerDomainRegistry`/`PowerController` solely owns modeled power-domain state/transitions; do not route
  `POWER_STATE_REQUEST` to QEMU and never report QEMU HALT/RESET as hardware power removal/retention loss
  unless separately modeled and tested. Until QWP-3 exists and is qtest-proven, SystemC control calls return
  explicit `UNSUPPORTED` and legacy dev 90 reset remains the working path; never report fake CPU reset/power
  success. When available, test CPU reset vector/release, reset during DMA/job; power-domain transitions are
  tested separately through SystemC power controller.
- **Simulation time-sync policy:** global timestamp is one authoritative SystemC sim-time source; QEMU CPU
  timers/architectural clocks remain QEMU-owned. Cross-boundary timestamp/IRQ/event ordering follows the Phase 0
  `docs/architecture/qemu-systemc-time-sync.md` policy and measured `QEMU_CLOCK_VIRTUAL`/SystemC sync behavior;
  no claim of synchronized global CPU/SystemC time until Phase 0 evidence, and no host wall-clock fallback.
- **Phase 5.5 gate:** Phase 7 starts only after Phase 5.5; if Phase 5.5 needs reset/control/IRQ endpoints,
  use the legacy paths and contract stubs, not unproven Phase 7 features.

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
top composition, `Makefile`, docs/traceability. Bind reset/release/power control to the Phase 1
`ControlClient` interface (explicit `UNSUPPORTED` until QEMU endpoint exists). Coordinate QEMU
sysctrl/mailbox/GIC owner transition as separate QEMU-fork change when moving beyond QEMU-owned baseline.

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
- Global timestamp monotonic/capture/compare; no host wall-clock dependency; time-sync policy tests per
  `docs/architecture/qemu-systemc-time-sync.md` (ordering/monotonicity; no synchronized global-time claim
  without evidence).
- Control client: CPU execution/reset calls return explicit `UNSUPPORTED` when QWP-3 endpoint is absent; if
  QWP-3 passes, real-QEMU tests verify reset/release/halt/stop ordering and never report them as power
  removal/retention. SystemC power-domain state/transitions are tested separately through Phase 7
  `PowerDomainRegistry`/`PowerController`; no `POWER_STATE_REQUEST` to QEMU, no fake success.
- Single-owner audit: no duplicate clock/reset/PLL/MHU/timestamp/IRQ implementation in Phase 9/10; ownership
  matrix updated.

## Acceptance gate

- Reset isolation, MHU round-trip, power-off admission, clock/PLL lock visibility, IRQ routing tests pass;
  legacy 5 binaries + QEMU 37/37 pass.
- Exactly one owner per sysctrl/mailbox/GIC/IRQ state documented in ownership matrix; no duplicate state.
- Phase 7 docs/traceability updated (single-owner infrastructure table, control endpoint status, time-sync
  policy); Phase 8/9/10 entry criteria met. Phase 9/10 plans reference Phase 7 as the only infrastructure
  owner.

## Risks / TBDs

- QEMU sysctrl/mailbox/GIC ownership overlap; migration requires coordinated QEMU patches/tests; dual owner
  prohibited.
- Exact vendor reset/power/clock dependency ordering is `TBD-TRM`; boot sequence must stay configurable.
- Multi-domain synchronization: all CPUs are in one QEMU process; do not claim multi-QEMU time coordination.
