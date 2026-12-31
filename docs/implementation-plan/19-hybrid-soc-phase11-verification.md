# Hybrid SoC Phase 11 — Full verification, performance tuning and release

Status: planned (gated; final phase after Phases 0–10 accepted)
Depends on: all preceding phases; Phase 0 QEMU rebuild/CPU manifest; Phase 1–10 acceptance gates
Spec: spec §14, §16 Phase 11, §18, §20, Appendix C

## Goal

Prove the complete reduced hybrid platform end to end, tune performance without changing functions, and
publish reproducible evidence, limitations, unsupported-feature manifest and release manifest.

## Review corrections (plan review 2026-12-31) — mandatory verification updates

- **Phase 5.5 bootable slice is an early gate and a regression case:** its real-QEMU firmware run
  (MMIO→SystemC IP→fabric/SMMU/DRAM→QEMU RAM→IRQ→CPU verify + reset/cancel + run manifest) must be repeated in
  Phase 11 with the final build; failure blocks final sign-off. No "direct C++ unit test only" evidence is
  accepted as end-to-end proof.
- **Architecture/ownership references:** verification reports cite and verify against
  `20-hybrid-soc-integration-contracts.md` (ownership diagram, QEMU boundary, memory accessibility matrix, DMA
  routing/SMMU ownership, revised dependency graph) and Phase 0 `qemu-systemc-time-sync.md`; check that
  implementation/owner tables match actual transaction paths and reject duplicate owner/backing.
- **Time-sync verification:** run Phase 0 time-sync prototype tests in the final environment; record measured
  QEMU virtual clock vs SystemC time behavior across blocking MMIO, DMA, IRQ and timed jobs, monotonicity,
  drift/deadlock checks and timestamp ordering. No synchronized global CPU/SystemC time claim without evidence;
  host wall-clock never used for modeled timestamps.
- **Integration-contract verification:** test manifest-driven generic proxy/device-ID allocation, IRQ
  aggregator/wire expansion, SystemC→QEMU control interface (or explicit `UNSUPPORTED` when no endpoint),
  address-map manifest/QEMU drift check, memory accessibility policy (CPU-visible vs hardware-local/DMA-only),
  SMMU single-owner/no-double-translation and pre-translated route evidence (D3). Gated/test-only devices must
  not be reported as QEMU-visible.
- **Phase 5.5 gate / sequence:** Phase 11 runs after all phases and after the Phase 5.5 pass; if any gate
  failed, list it as blocking rather than averaging results.

## Tasks

1. **Full verification suites**
   - Run all unit tests (common/config/map/registries/memory/fabric/smmu/dram/IPs/system/peripheral).
   - Run all standalone subsystem/IP test binaries (existing 5 + new).
   - Run all QEMU `autovsoc-v1` qtests with fresh QEMU (exact commit) and fresh `build/autovsoc-cosim`;
     include all SystemC qtests and every legacy ABI regression test.
   - Add/execute end-to-end scenarios:
     - A Application boot: AArch64 firmware/RTOS/Linux boots; version/map discovery; IRQ init; IP MMIO access.
     - B Camera to display: 2 synthetic cameras, CSI-RX capture, ISP/LDC, optional NPU, DPU display; frame IDs,
       golden checksum, DMA counters, IRQs.
     - C Secure boot: metadata/signature/lifecycle/OTP policy; release APP on success; reject invalid/revoked
       with reason; secret-free trace.
     - D DMA contention: ISP/LDC/NPU/GPU/Ethernet concurrent; WRR/QoS fairness, bytes, wait/bandwidth counters.
     - E Safety fault: DCLS mismatch/sensor fault; Safety Monitor reaction; IRQ/reset/isolation only configured
       domains.
     - F SCP power sequence: SCP powers down NPU; request blocked/deferred; wake; NPU reinit/accepts command.
     - G Phase 5.5 bootable slice rerun: real QEMU APP firmware MMIO→ISP/LDC/SIP→fabric/SMMU/DRAM→QEMU RAM→IRQ
       →CPU verify; reset/cancellation; deterministic repeat; run manifest.
2. **Fabric/MMU/memory mandatory matrices** (spec §14.2–14.3): address decode/unmapped/overlap/overflow/burst
   split/4KiB boundary/WRR fairness/weighted/queue full/target contention/independent targets/reset queued and
   during service/target error/security attributes/stream isolation/trace correlation; memory ROM/SRAM/sparse
   DRAM/cross-page/bank/row hit/conflict/turnaround/saturation/visibility/reset-preserve.
3. **IP golden/error matrices** (spec §14.4): CSI/camera, ISP/LDC, NPU, HSM/SIP, OTP/lifecycle, Secure Debug,
   GPU/DPU, Codec, PCIe, UFS, Ethernet, CAN, SAIL, SCP, Watchdog — positive/negative, fault injection, reset,
   IRQ, unsupported-operation explicit errors.
4. **QEMU integration tests** (spec §14.5): CPU reset vector/Boot ROM; MMIO each SystemC IP; generic proxy/
   device-ID/IRQ aggregator/control-client contract tests; IRQ reaches intended CPU; CPU reset/release/power
   via approved endpoint or explicit `UNSUPPORTED`; SystemC DMA to QEMU RAM through pre-translated route;
   CPU/DMA shared visibility per cache policy and memory accessibility matrix; QEMU restart/disconnect no
   dangling request; multi-QEMU sync only if implemented (currently not); QEMU virtual clock vs SystemC time
   sync tests (measured, no false global-time claim).
5. **Performance tuning/limits**
   - Benchmark developer PC by profile (`functional`, `fast_virtual_platform`, `timed`, gated
     `architectural_fabric` only if validated); optimize allocations/queues without changing functions;
     deterministic replay; bounded queue/frame/tensor limits; sparse backing.
   - Metrics: DMA bytes/bursts per master/target, queue wait/service, WRR grants/starvation, MMU TLB/faults,
     DRAM row hits/conflicts/bandwidth, SRAM occupancy, frame/NPU/display counts, security/safety events.
6. **Capability/release documentation**
   - Feature/unsupported manifest: every subsystem implemented or explicitly out-of-scope with rationale;
     CPU capability manifest (A720AE/R52/M85 TCG model caveats, no PACBTI, no caches, TCM gap, no vendor
     fidelity); memory mode (`qemu_direct` and CPU bypass); no cycle accuracy/coherency/vendor claims.
   - Release manifest per Appendix C: model version, git repo/commit, QEMU repo/commit/executable/version,
     SystemC/TLM versions, compiler/standard, host OS/arch, SoC preset, execution profile, CPU backend manifest,
     CPU memory mode, SMMU owner/profile, memory backing owner, enabled subsystems, unsupported features,
     known transaction bypasses, trace config, input image/firmware hashes, test command list, test results.
     Also record: Phase 5.5 result, time-sync policy/evidence status, generic proxy/IRQ/control endpoint status,
     device ownership table, address-map manifest version/hash, memory accessibility policy and D3 routing
     decision/evidence.
   - Update `docs/architecture/limitations.md`, `docs/verification/final-report.md`,
     `docs/verification/requirements-to-tests.md` (complete spec §3–14 traceability), README, register maps and
     IP specs; update plan statuses.

## Files

**Add:**
```text
docs/verification/hybrid-final-report.md
docs/verification/release-manifest.md
docs/verification/unsupported-features.md
docs/verification/traceability.md (or complete requirements-to-tests.md)
tests/e2e/  (scripts/binaries for scenarios A–F)
```

**Modify:** `docs/architecture/limitations.md`, `docs/verification/requirements-to-tests.md`, `README.md`,
`docs/README.md`, `Makefile` (final test targets), `configs/*.json` (final validated presets), plan status files.

**No new IP features; no ABI changes at this phase.**

## Final acceptance gate (spec §20 / §18)

1. Every reference subsystem implemented or explicitly out-of-scope with rationale.
2. Every enabled IP has programming interface, state machine, reset association, interrupt behavior and
   documented data path.
3. Every DMA-capable IP uses a registered logical master + common fabric in profiles claiming shared-fabric
   behavior.
4. Every configured SMMU stream has bypass/translation/abort + fault reporting.
5. Memory model provides SRAM, TCM, Boot ROM, DRAM classes; DRAM timing/contention statistics.
6. Security/lifecycle/OTP/secure boot/debug have positive/negative tests.
7. Video acquisition→ISP/LDC→display has end-to-end golden test.
8. NPU/GPU reduced ops produce deterministic outputs.
9. SAIL DCLS/Safety Monitor detect injected fault and execute configured reaction.
10. SCP controls power/clock/reset and exchanges MHU notifications.
11. High-speed interfaces support transaction/data movement and error behavior.
12. CPU limitations/memory bypasses/timing abstractions visible in capability manifest.
13. Functional/fast/timed profiles pass specified tests.
14. No fake-success stubs; unsupported operations return explicit errors; all test commands/exit codes/results
    captured; clean build and QEMU qtests pass.
15. Release manifest complete and reproducible; exact QEMU/SystemC/GCC versions, commits and profile recorded.
16. Phase 5.5 bootable slice passes with final build (real QEMU firmware MMIO/DMA/IRQ/CPU verification,
    reset/cancellation, deterministic repeat) and is included in the test evidence.
17. Validation includes time-sync evidence (no unsupported global-time claim), integration-contract tests
    (proxy/IRQ/control/address-map drift/memory accessibility), single-owner DMA/SMMU/no-double-translation
    and memory-backing checks, with any gated/test-only device explicitly labelled.

## Risks / TBDs

- Any phase gate failure blocks final sign-off; do not downscope by silently dropping subsystems or faking
  execution (R52/M85/A720AE limits must stay visible).
- QEMU/SystemC time synchronization, CPU memory interception/architectural_fabric remain gated; if not
  implemented, label CPU bypass explicitly and exclude unsupported performance claims.
- Vendor-specific and hardware-only features remain `TBD-TRM`; external backends must stay optional and
  feature-detected.
- Test wall-clock time for full suites can be high; use reduced compact profiles/deterministic seeds while
  preserving subsystem presence and behavior.
