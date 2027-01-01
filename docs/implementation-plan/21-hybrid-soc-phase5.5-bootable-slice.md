# Hybrid SoC Phase 5.5 — Bootable Hybrid Vertical Slice (must-pass)

Status: implemented and verified (2027-01-01; see `docs/verification/phase5.5-report.md`; QEMU commit
`23090de879d4a3f96c4ae5e1c129612d643dd7d1`; functional + timed guest runs pass deterministically)
Evidence: `firmware/hybrid_slice/`, `tests/e2e/test_hybrid_slice.py`, QEMU qtests
`qwp1-smmu-mmio`/`qwp1-cap-off-fallback`/`qwp4-pretranslated-dma`, 11/11 standalone + 40/40 qtests.
Depends on: Phase 0–5 accepted and green (QEMU rebuild, config/address map/registries, MemoryService, DmaFabric,
SystemMmu/firewall, DRAM controller) plus the required QWP(s) from `20-hybrid-soc-integration-contracts.md`
§1.7: **QWP-1 mandatory** for the SMMU guest MMIO window, **QWP-4 mandatory** for pre-translated DMA to QEMU
RAM; **QWP-2 only if** guest-deliverable new IRQ wires are used (otherwise poll fault/status via MMIO with
legacy completion IRQ); **QWP-3 only if** SystemC-controlled QEMU CPU execution/reset actions are used
(legacy dev 90 reset is supported without QWP-3); controlling spec: §2.5, §2.6, §14.5, §16, §21 Sprint E

## Goal

Prove the QEMU + SystemC hybrid architecture works with **actual AArch64 guest firmware execution under QEMU
TCG**, before expanding to camera/NPU/display/SAIL/SCP/HSIO. This is not a direct SystemC C++ unit test and
not a host qtest performing the driver's register accesses.

## Required end-to-end flow

```text
QEMU APP CPU (2x cortex-a720ae) executing real AArch64 bare-metal guest firmware under QEMU TCG
   -> guest CPU MMIO instructions via Remote-Port proxy
   -> SystemC ISP / LDC / SIP register targets
   -> guest programs DMA/descriptors; SystemC job execution + DMA through the single 9-stage pipeline:
      firewall -> IOVA 4KiB split -> SystemMmu translation/permissions -> decode -> PA region split ->
      burst split -> queue/WRR -> MemoryService/DRAM front-end
   -> QemuRamBackend -> Remote-Port dev20 -> QEMU guest RAM (pre-translated/direct QWP-4 route)
   -> SystemC IRQ -> QEMU IRQ route -> guest CPU/GIC observes IRQ
   -> guest IRQ handler/poll reads status, clears/W1C, CPU loads DMA output from guest RAM and verifies
      expected bytes/golden digest; guest reports result via serial/semihosting/result record
   -> guest/approved reset path tests cancellation (no stale completion/IRQ/output)
```

## Guest-side execution requirements (normative)

- **Guest execution:** all IP driver operations must be executed by real AArch64 guest instructions running
  under QEMU TCG on the APP CPUs (bare-metal deterministic firmware). Host qtest/harness **must not** perform
  the IP driver's MMIO reads/writes, trigger DMA, poll IP status, clear IRQ/W1C, or write/verify the DMA
  output on the guest's behalf. The host harness may only load/launch QEMU with the firmware, provide
  config/run-manifest inputs, wait for guest completion, and collect guest-reported results (serial log,
  semihosting/PSCI exit code, or a result record the guest itself writes) and QEMU exit status.
- **Guest driver sequence:** guest configures ISP/LDC through MMIO (or SIP SHA-256/AES optionally), sets up
  descriptors/buffers, triggers DMA, receives or polls completion, reads and verifies output bytes/golden
  digest; if IRQ mode is selected, the guest installs its own vector/handler, receives the IRQ, clears/W1C in
  the IP's register and explicitly acknowledges it, and verifies no duplicate/stale IRQ. For new SMMU MMIO
  registers guest uses the 32-bit LOW/HIGH pair contract (32-bit accesses LOW→HIGH or a 64-bit guest load/store
  split by QWP-1); tests must cover both 32-bit pair accesses and 64-bit guest accesses, including
  commit-on-HIGH side-effect and snapshot reads, and rejection of 8/16-bit/unaligned access where testable.
- **SMMU guest programming sequence (mandatory):** because guest CPU writes to StreamTable/page-table memory
  bypass SystemC, guest firmware must execute: (1) write context record and page-table descriptors to guest
  RAM; (2) `DSB SY`; (3) write `SMMU_INV_CMD` (CONTEXT/ALL/RANGE) LOW then HIGH (or 64-bit store), verifying
  no BUSY error; (4) poll `SMMU_INV_STATUS` until `BUSY=0` and `ERROR=0`; (5) trigger DMA. Tests include a
  stale-TLB rejection check after valid invalidation (mapping change takes effect only after sequence) and an
  invalid-command error path (no partial invalidation/no DMA effect).
- **Integrated non-identity SMMU translation test:** guest programs the SystemC SMMU context/stream table and
  page tables (in guest RAM) through the QWP-1 SMMU MMIO window with a **non-identity** IOVA→PA mapping
  (IOVA != PA, e.g. non-contiguous PFNs), follows the mandatory software sequence, configures ISP/LDC DMA
  addresses as IOVA, triggers the job, and verifies output at the expected PA in guest RAM (and a sentinel at
  the identity/aliased address unchanged). This proves the real translation path (stage 3 IOVA 4 KiB split →
  stage 4 walk/TLB/permissions → stage 5 decode → stage 6 PA split → target), not identity/BYPASS behavior.
- **Integrated SMMU fault/no-side-effect test:** guest programs an invalid/unmapped/denied translation (e.g.
  invalid descriptor or `R/W`/security denial), fills destination with a sentinel, triggers DMA, and verifies
  the guest-visible fault (via QWP-2 IRQ if enabled or by polling `SMMU_FAULT_STATUS`/`SMMU_FAULT_INFO` and
  IP status without QWP-2) and that the destination sentinel is unchanged (no target write, no stale
  completion/IRQ). Both tests run through real guest MMIO, not host calls.
- SystemC ISP/LDC/SIP use the shared SystemC `DmaFabric`/`SystemMmu`/DRAM timing path from Phase 3–5 and the
  approved **QWP-4** pre-translated/direct QEMU route (no double QEMU fabric/SMMU arbitration/translation);
  pipeline order is exactly `20-hybrid-soc-integration-contracts.md` §4.2–4.3. **QWP-1 is mandatory** for the
  SMMU guest MMIO window; QWP-2/QWP-3 are not required unless their specific optional features are exercised.
- **CPU–DMA cache visibility test + mode record (P1):** Phase 5.5 runs in manifest-declared `simulation` mode by
  default (buffers use QEMU backend memory semantics); test sequence is guest CPU writes source/descriptor
  buffer → guest triggers DMA → SystemC DMA reads and verifies payload/digest → SystemC DMA writes destination
  → guest CPU reads/verifies output. If a `hardware_oriented` scenario is run, guest uses non-cacheable
  mappings or explicit cache clean/invalidate operations before/after DMA; run manifest/report records mode
  and exactly which cache-maintenance operations were modeled vs skipped. A pass proves visibility under the
  selected model semantics only, **never** hardware cache coherency.
- **Async timed worker progress/time-sync test:** guest starts a timed DMA/job via MMIO and receives `BUSY`;
  QEMU guest continues executing/polling while SystemC `SC_THREAD` worker wakes from `wait(sc_time)`/DMA and
  raises completion IRQ; guest observes completion/IRQ only after status/result is visible. Run manifest
  records evidence for causality/monotonicity/no-deadlock/IRQ-ordering/timed-progress/repeatability
  (`20-hybrid-soc-integration-contracts.md` §5); failure treats async timed jobs as blocked.
- QEMU guest RAM is QEMU-backed (`QemuRamBackend`); CPU direct RAM bypass is explicitly reported in the
  effective config/run manifest (`qemu_direct`), not hidden.
- IRQ path: SystemC IP completion/error reaches the intended QEMU CPU through the approved IRQ route; legacy
  8-wire mapping (dev 500) is used when QWP-2 is not enabled: completion IRQ may use legacy wires, and SMMU
  fault status may be polled via MMIO. Only if guest-deliverable new IRQ wires beyond legacy dev 500 are used
  is QWP-2 mandatory; each IP retains MMIO status/enable/W1C.
- Reset/cancellation: legacy dev 90 reset is supported without QWP-3; QWP-3 is required only if the slice uses
  SystemC-controlled QEMU CPU reset/release/halt/stop actions. Guest/approved reset resets an IP during an
  active timed job; guest verifies no stale IRQ/completion/output and QEMU continues. QEMU `HALT`/`RESET` is
  never reported as hardware power removal/retention; SystemC power-domain state remains separately owned and
  is not required by this slice.
- Run manifest records: QEMU commit/binary version (including exact QWP commits enabled), SystemC/GCC
  version, manifest/schema version, profile, CPU memory mode (`qemu_direct`), cache visibility mode and
  cache-maintenance ops modeled/skipped, time-sync policy/acceptance evidence, enabled SLICE devices, QWP
  gates passed, known bypasses, test commands/results.

## Acceptance tests

1. Guest boot: 2× APP CPUs execute guest firmware under QEMU TCG and access a SystemC IP MMIO proxy; **guest
   instructions** read version / write registers / observe status. Host harness only boots/collects.
2. Guest driver job: guest firmware starts ISP (and/or LDC/SIP) through MMIO; SystemC DMA reads/writes QEMU
   guest RAM through the approved QWP-4 route; **guest CPU** reads and verifies expected output bytes/golden
   digest; host harness verifies guest-reported digest/exit status, not register operations.
3. Guest MMIO width tests (QWP-1): guest performs aligned 32-bit LOW/HIGH pair accesses and native 64-bit
   loads/stores to the SMMU generic group; verifies little-endian values, LOW-write staging/HIGH-commit
   atomicity for `SMMU_INV_CMD`, coherent LOW-read/HIGH-snapshot reads, and explicit error for unaligned or
   8/16-bit accesses where the guest/fault path supports observing it; two APP CPUs must yield distinct
   requester IDs (QWP-1 `CAP_BUSACCESS_EXT_REQUESTER_ID` negotiated) and interleave pairs without mixing, a
   split 64-bit pair keeps the same requester ID, HIGH-without-LOW returns `INCOMPLETE_PAIR`; legacy 32-bit
   IP ABI still works. If capability negotiation is absent, requester falls back to 0 and multi-CPU isolation
   is not claimed.
4. SMMU programming sequence + invalidation: guest writes context/page-table memory, executes `DSB SY`, issues
   `SMMU_INV_CMD` (LOW→HIGH/64-bit), polls `SMMU_INV_STATUS` to completion, verifies forced error path
   (invalid opcode/unknown stream/range wrap) leaves mappings untouched, then modifies a mapping and verifies
   stale TLB entry is rejected only after valid invalidation (new PA used after completion).
5. Guest IRQ mode (legacy dev 500 completion wires without QWP-2, or QWP-2 if enabled): guest handler receives
   SystemC completion IRQ through QEMU GIC/NVIC route, clears/W1C through guest MMIO, acknowledges, and verifies
   no duplicate/stale IRQ; guest reports result. If QWP-2 is not enabled, SMMU fault status is polled instead.
6. Integrated non-identity SMMU translation (QWP-1 + QWP-4): guest programs non-identity IOVA→PA page
   tables/context via the SMMU guest MMIO window, follows items 3–4 sequence, triggers DMA with IOVA, verifies
   output at expected PA and sentinel unchanged at identity/aliased address; proves real translation (not
   BYPASS/identity), with TLB hit/miss behavior observable in trace/result.
7. Integrated SMMU fault/no-side-effect: guest triggers translation fault/permission denial/invalid descriptor
   (including stage-2 IOVA-range and stage-6 PA-region denial) with sentinel destination; guest observes
   explicit fault/error (polled MMIO or QWP-2 IRQ if present), destination sentinel unchanged, no stale
   completion/IRQ; host only records guest result.
8. Timed/fabric path: deterministic busy/status and output commit ordering; `qemu_direct` CPU bypass reported;
   no double timing (only one fabric/SMMU/DRAM controller accounts latency), explicit `T_page_walk_ns` on walk.
9. Reset/cancellation: legacy dev 90 (or QWP-3 only if SystemC CPU execution/reset actions are used) reset
   during active job yields `RESET_CANCELLED`/no stale completion/IRQ; committed bytes remain per policy;
   guest/QEMU continues running; no HALT/RESET result is reported as power removal.
10. Cache visibility: guest CPU writes source/descriptor buffer; SystemC DMA reads/checks payload/digest;
    DMA writes destination; guest CPU reads/verifies; manifest records `simulation`/`hardware_oriented` mode
    and cache-maintenance operations modeled vs skipped; report explicitly states no hardware coherency proof.
11. Async timed/worker progress: guest triggers timed job, observes BUSY, continues polling/executing; SystemC
    worker progresses to completion/IRQ; status-before-IRQ ordering and no deadlock confirmed; evidence
    recorded per doc 20 §5.
12. Run twice (repeatability): identical guest golden output and deterministic config/manifest; full legacy 5
    test binaries and QEMU 37/37 still pass.

## Files / deliverables

**Add:**
```text
firmware/hybrid_slice/                  # bare-metal AArch64 guest firmware: driver, page tables/SMMU
                                        # scenarios, IRQ handler, digest/result protocol, linker/build scripts
tests/e2e/test_hybrid_slice.py|sh       # host harness: boot QEMU + collect guest result ONLY
docs/verification/phase5.5-report.md    # commands, exit codes, guest output, run manifest, QWP/bypass disclosure
configs/compact.json (update slice settings; include guest/SMMU scenario config)
```

**Modify:** QEMU-side qtest harness only if new QWP endpoints are used (QWP patches in QEMU repository, not
cosim); `docs/architecture/limitations.md`, `docs/verification/requirements-to-tests.md`; update plan statuses.

## Acceptance gate

- Real AArch64 guest firmware under QEMU TCG (not C++ unit test, not host qtest MMIO) configures an IP through
  guest MMIO, triggers DMA, receives/polls completion, executes IRQ handler if IRQ mode, and verifies output
  bytes/golden digest; host harness only boots/collects results.
- Guest 32-bit LOW/HIGH and 64-bit MMIO access tests pass through QWP-1; SMMU mandatory programming sequence
  (write records → DSB SY → INV_CMD → poll INV_STATUS → DMA) and stale-TLB/invalidation error tests pass.
- CPU–DMA cache visibility test passes in declared mode (default `simulation`), with cache-maintenance
  operations modeled/skipped recorded and no hardware coherency claim; async worker progress/time-sync
  evidence (causality/monotonicity/no-deadlock/IRQ-ordering/repeatability) recorded and passing.
- Integrated non-identity SMMU translation test passes (IOVA != PA, expected PA output + sentinel) and
  SMMU fault/no-side-effect test passes (explicit fault/error, sentinel unchanged, no stale IRQ/completion).
- Required QWP gates: **QWP-1 passed** (SMMU guest MMIO window), **QWP-4 passed** (pre-translated DMA);
  QWP-2 passed only if new guest-deliverable IRQ wires are used (otherwise polling + legacy dev 500 completion
  IRQ); QWP-3 passed only if SystemC-controlled CPU execution/reset actions are used (legacy dev 90 reset
  otherwise). No functionality from an unpassed QWP is required. No double arbitration/timing/translation;
  ownership matrix matches actual path; reset/cancellation passes; run manifest contains QEMU/SystemC/QWP
  versions, manifest version, `qemu_direct` bypass and exact results.
- Existing legacy tests and QEMU 37/37 remain green.
- If gate fails, do not start Phase 6–10 IP expansion; fix contracts/routing/QWP first.

## Risks / TBDs

- **Mandatory external QEMU dependencies:** QWP-1 (generic SMMU MMIO proxy group with 32/64-bit access split)
  and QWP-4 (pre-translated DMA route) must be implemented and qtest-proven in the QEMU fork before the slice
  can pass. QWP-2 (new IRQ wires) and QWP-3 (CPU execution/reset control) remain optional for this slice;
  polling fault status and legacy dev 90 reset are supported without them. These are external QEMU
  dependencies, not Phase 0/1 cosim source edits.
- Guest firmware complexity (AArch64 boot, MMIO driver with 32/64-bit access, SMMU page-table/context
  programming sequence, invalidation polling, IRQ vector/handler, result protocol) is bounded to the reduced
  slice; Linux/driver completeness remains future acceptance.
- Time sync must follow Phase 0 `qemu-systemc-time-sync.md` policy; no synchronized CPU/SystemC timestamp
  claim before evidence; host wall-clock never used for modeled time.
- Host result collection must not perform guest driver operations; audit the harness to ensure it only
  boots/collects guest-reported output.
