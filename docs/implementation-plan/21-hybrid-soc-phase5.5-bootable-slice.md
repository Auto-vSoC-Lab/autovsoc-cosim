# Hybrid SoC Phase 5.5 — Bootable Hybrid Vertical Slice (must-pass)

Status: planned (gated; mandatory integration milestone after Phase 5, before Phase 6+)
Depends on: Phase 0–5 accepted and green (QEMU rebuild, config/address map/registries, MemoryService, DmaFabric,
SystemMmu/firewall, DRAM controller) plus required QWP(s) from `20-hybrid-soc-integration-contracts.md` §1.7
(QWP-4 required for the migrated SystemC fabric/SMMU DMA path; QWP-1/2/3 only if their endpoints are used);
controlling spec: §2.5, §2.6, §14.5, §16, §21 Sprint E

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
  the IP's register and explicitly acknowledges it, and verifies no duplicate/stale IRQ. The guest reports
  PASS/FAIL and the digest via the guest output record; host only parses/records that result.
- **Integrated non-identity SMMU translation test:** guest programs the SystemC SMMU context/stream table and
  page tables (in guest RAM) with a **non-identity** IOVA→PA mapping (IOVA != PA, e.g. non-contiguous PFNs),
  configures ISP/LDC DMA addresses as IOVA, triggers the job, and verifies output at the expected PA in guest
  RAM (and a sentinel at the identity/aliased address unchanged). This proves the real translation path
  (stage 3 IOVA 4 KiB split → stage 4 walk/TLB/permissions → stage 5 decode → stage 6 PA split → target),
  not identity/BYPASS behavior.
- **Integrated SMMU fault/no-side-effect test:** guest programs an invalid/unmapped/denied translation (e.g.
  invalid descriptor or `R/W`/security denial), fills destination with a sentinel, triggers DMA, and verifies
  the guest-visible fault/error/IRQ ack and that the destination sentinel is unchanged (no target write, no
  stale completion/IRQ). Both tests run through real guest MMIO, not host calls.
- SystemC ISP/LDC/SIP use the shared SystemC `DmaFabric`/`SystemMmu`/DRAM timing path from Phase 3–5 and the
  approved **QWP-4** pre-translated/direct QEMU route (no double QEMU fabric/SMMU arbitration/translation);
  pipeline order is exactly `20-hybrid-soc-integration-contracts.md` §4.2–4.3.
- QEMU guest RAM is QEMU-backed (`QemuRamBackend`); CPU direct RAM bypass is explicitly reported in the
  effective config/run manifest (`qemu_direct`), not hidden.
- IRQ path: SystemC IP completion/error reaches the intended QEMU CPU through the approved IRQ route; legacy
  8-wire mapping is used unless QWP-2/new IRQ contract is enabled for new wires; each IP retains MMIO
  status/enable/W1C.
- Reset/cancellation: guest/approved reset path (legacy dev 90 or QWP-3 control endpoint if passed) resets an
  IP during an active timed job; guest verifies no stale IRQ/completion/output and QEMU continues.
- Run manifest records: QEMU commit/binary version (including exact QWP commits enabled), SystemC/GCC
  version, manifest/schema version, profile, CPU memory mode (`qemu_direct`), enabled SLICE devices, QWP
  gates passed, known bypasses, test commands/results.

## Acceptance tests

1. Guest boot: 2× APP CPUs execute guest firmware under QEMU TCG and access a SystemC IP MMIO proxy; **guest
   instructions** read version / write registers / observe status. Host harness only boots/collects.
2. Guest driver job: guest firmware starts ISP (and/or LDC/SIP) through MMIO; SystemC DMA reads/writes QEMU
   guest RAM through the approved QWP-4 route; **guest CPU** reads and verifies expected output bytes/golden
   digest; host harness verifies guest-reported digest/exit status, not register operations.
3. Guest IRQ mode: guest handler receives SystemC completion/error IRQ through QEMU GIC/NVIC route, clears/W1C
   through guest MMIO, acknowledges, and verifies no duplicate/stale IRQ; guest reports result.
4. Integrated non-identity SMMU translation: guest programs non-identity IOVA→PA page tables/context,
   triggers DMA with IOVA, verifies output at expected PA and sentinel unchanged at identity/aliased address;
   proves real translation (not BYPASS/identity), with TLB hit/miss behavior observable in trace/result.
5. Integrated SMMU fault/no-side-effect: guest triggers translation fault/permission denial/invalid descriptor
   with sentinel destination; guest observes explicit fault/error/IRQ, destination sentinel unchanged, no
   stale completion/IRQ; host only records guest result.
6. Timed/fabric path: deterministic busy/status and output commit ordering; `qemu_direct` CPU bypass reported;
   no double timing (only one fabric/SMMU/DRAM controller accounts latency), explicit `T_page_walk_ns` on walk.
7. Reset/cancellation: guest/approved reset during active job yields `RESET_CANCELLED`/no stale completion/IRQ;
   committed bytes remain per policy; guest/QEMU continues running.
8. Run twice (repeatability): identical guest golden output and deterministic config/manifest; full legacy 5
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
- Integrated non-identity SMMU translation test passes (IOVA != PA, expected PA output + sentinel) and
  SMMU fault/no-side-effect test passes (explicit fault/error, sentinel unchanged, no stale IRQ/completion).
- Required QWP(s) passed with exact QEMU commit(s); no double arbitration/timing/translation; ownership matrix
  matches actual path; reset/cancellation passes; run manifest contains QEMU/SystemC/QWP versions, manifest
  version, `qemu_direct` bypass and exact results.
- Existing legacy tests and QEMU 37/37 remain green.
- If gate fails, do not start Phase 6–10 IP expansion; fix contracts/routing/QWP first.

## Risks / TBDs

- Requires QWP-4 (and QWP-1/2/3 if new proxy/IRQ/control endpoints are used) implemented and qtest-proven in
  the QEMU fork before the slice can pass; until then the slice stays blocked and no guest-visible new IP
  claim may be made. These are external QEMU dependencies, not Phase 0/1 cosim source edits.
- Guest firmware complexity (AArch64 boot, MMIO driver, page-table construction, IRQ vector/handler, result
  protocol) is bounded to the reduced slice; Linux/driver completeness remains future acceptance.
- Time sync must follow Phase 0 `qemu-systemc-time-sync.md` policy; no synchronized CPU/SystemC timestamp
  claim before evidence; host wall-clock never used for modeled time.
- Host result collection must not perform guest driver operations; audit the harness to ensure it only
  boots/collects guest-reported output.
