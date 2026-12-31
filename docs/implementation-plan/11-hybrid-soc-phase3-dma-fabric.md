# Hybrid SoC Phase 3 — Shared DMA Fabric

Status: planned (gated; not authorized until Phase 2 accepted)
Depends on: Phase 2 (`10-hybrid-soc-phase2-memory-service.md`) + Phase 1 registries/address map
Spec: spec §4, §16 Phase 3, §14.2 mandatory fabric tests

## Goal

Replace isolated per-IP DMA timing with one shared SystemC transaction scheduler (transaction-accurate,
non-cycle-accurate) covering routing, burst splitting, queueing, arbitration and latency, while keeping
Functional profile unchanged and avoiding duplicate timing.

## Interfaces and contracts

- `DmaAttributes { uint16_t logical_master_id; uint16_t stream_id; uint32_t substream_id; SecurityState
  security; PrivilegeLevel privilege; uint8_t qos; AccessType access_type; MemoryAttribute memory_attr;
  uint32_t generation; }`
- `DmaPayload` / `using DmaPayloadHandle = std::shared_ptr<DmaPayload>`: immutable owned byte buffer
  (`length`, data view) with refcounted lifetime; no raw `uint8_t *data` in `DmaRequest`, queued entries or
  split-burst objects.
- `DmaRequest { uint64_t address; DmaCommand command; DmaPayloadHandle payload; size_t payload_offset;
  size_t length; DmaAttributes attributes; uint64_t request_id; uint64_t parent_request_id; ... }`
- `DmaBurst { DmaPayloadHandle payload; size_t payload_offset; size_t length; uint64_t request_id;
  uint64_t burst_id; ... }` (shares the parent handle; offset/length identify the slice).
- `DmaResult { DmaError error; uint64_t bytes_completed; uint32_t bursts_completed; sc_time queue_wait;
  sc_time service_time; tlm_response_status response; }`
- Lifetime contract: the caller may drop its `DmaPayloadHandle` after enqueue because ingress/queue/burst/
  in-flight state each holds a handle; payload stays alive until every child burst completes, faults or is
  cancelled. A synchronous/bypass path that does not enqueue may borrow a caller buffer only for the duration
  of the call and must be explicitly flagged; it may never store a bare pointer. Cancellation/reset releases
  handles only after callbacks/in-flight work finish; no dangling pointer/double free. Tests exercise
  enqueue→release, split shared slices, cancel/reset, and synchronous borrow.
- `DmaInitiator`/`DmaPort` IP-facing interface; `LegacyDmaChannelAdapter` wraps current `DmaChannel` for
  unmodified ISP/LDC/SIP.
- `SocTransaction`/TLM extension carries `logical_master_id`, `stream_id`, security/privilege/access/cache
  attributes, request/burst IDs, generation; implement/test `clone()`/`copy_from()`.
- Namespaces: logical master ID vs StreamID vs legacy Remote-Port master ID remain separate (Phase 1 registry).

## Review corrections (plan review 2026-12-31) — mandatory Phase 3 scope

Plan review requires the following before fabric is considered complete
(`20-hybrid-soc-integration-contracts.md` §4):

- **Managed transaction lifetime:** the interface declaration uses the refcounted `DmaPayloadHandle` above
  for `DmaRequest`, queued transactions and split `DmaBurst` objects; no raw `uint8_t *data` pointer is
  stored. Caller release after enqueue, shared split slices, cancellation/reset release and synchronous
  borrow are governed by the explicit lifetime contract above. TLM extension carries stable request/burst IDs
  and generation; test payload destruction/lifetime with queued requests and cancellation/reset.
- **Backpressure, cancellation, partial progress, ordering, errors:** explicit non-blocking `QUEUE_FULL` and
  timed blocking path with bounded limits; cancel/reset with generation increments drops uncommitted work and
  emits no stale completion/IRQ; multi-burst partial completion reports exact completed bursts/bytes (no
  rollback); per-master ordering (`DEVICE_STRICT`) preserved across splits; target error stops further bursts
  and returns explicit error; test each matrix case.
- **Canonical 9-stage pipeline:** Phase 3 and Phase 4 use the exact order in
  `20-hybrid-soc-integration-contracts.md` §4.2–4.3:
  1 master identity/request validation (Phase 3 ingress + registry) → 2 firewall (Phase 4; Phase 3 hook
  default ALLOW) → 3 IOVA 4 KiB segmentation (Phase 4; Phase 3 BYPASS hook segments at 4 KiB) → 4 SMMU
  translation/per-segment permissions (Phase 4) → 5 physical address decode (Phase 3 `AddressDecoder`) →
  6 physical region/target split (Phase 3) → 7 burst/beat split (Phase 3) → 8 per-target queue/WRR/timing
  (Phase 3) → 9 target memory service (Phase 2/5). Phase 3 installs fixed hooks for stages 2–4 with default
  allow/bypass; Phase 4 replaces them. No phase reorders these stages or adds another translation/arbitration.
- **Splitting rules:** split at 4 KiB boundaries in stage 3 (before translation), then at `SocAddressMap`
  physical region/target boundaries in stage 6 (after decode), then burst/beat limits in stage 7; no burst
  crosses a page/region/target. Tests cover 4 KiB split and adjacent-region split with distinct target/
  permission results.
- **DMA routing / SMMU single-owner contract:** implement the path table in
  `20-hybrid-soc-integration-contracts.md` §4.1 and record decision **D3** (QWP-4: option A `master_id=0`
  direct to QEMU `address_space_memory`, proven by QEMU source + qtest, vs option B new manifest master route
  in QWP-4 with qtest). QWP-4 is a separate QEMU-repository work package (contract §1.7), not a Phase 3 cosim
  change; Phase 3 migration of ISP/LDC/SIP requires QWP-4 pass before committing to QEMU RAM. Migrated
  SystemC-fabric masters must never use legacy QEMU fabric/SMMU master routes 2/3 (no double arbitration or
  double translation); if QWP-4 is not validated, migration stays gated. QEMU-native masters remain
  QEMU-owned until coordinated owner transfer.
- **Timing ownership (no double count):** each latency component has exactly one owner
  (`20-hybrid-soc-integration-contracts.md` §4.4):
  - DMA Fabric owns `T_ingress_ns`, `T_translation_ns` (including explicit `T_page_walk_ns`), `T_queue_wait_ns`,
    `T_arbitration_ns`, and `T_fabric_transfer_ns` = **NoC/link** setup latency + link data-transfer time
    (`setup_latency_ns + ceil(burst_bytes * 1e9 / fabric_link_bytes_per_second)`).
  - Phase 5 DRAM Controller owns target-service time inside `T_target_service_ns`: ACT/PRE/RCD/RP, bank
    scheduling/queue, row hit/conflict, read/write turnaround and **DRAM data burst transfer time** using the
    DRAM interface bandwidth (separate from the fabric link bandwidth). `T_target_service_ns` appears once in
    `T_request_ns`; the fabric must not add its own DRAM burst/latency term.
  - `T_response_ns` is fabric response-path overhead only; Remote-Port transport delay is not separately
    modeled and follows the Phase 0 `qemu-systemc-time-sync.md` policy.
- **Stage-6 `PostTranslationPolicy` hook from the start:** Phase 3 declares/namedly wires a
  `PostTranslationPolicy` hook at stage 6 (after stage-5 PA decode, before physical region/target splitting)
  with default `ALLOW`; Phase 4 replaces its implementation with PA-region/target permissions. Tests observe
  the hook position/order; no PA policy exists before PA decode.
- **DMA quiesce/drain for mapping changes/reclamation:** `SMMU_INV_CMD` does not cancel or drain in-flight
  transactions. Software must, for the affected master/stream: (1) stop issuing new DMA requests (disable
  IP/stream or software quiesce), (2) wait until fabric per-master outstanding count is zero and all target
  completions are observed (`DmaFabric` exposes quiesce/outstanding/drain status), (3) then write new
  page-table/context records + `DSB SY`, (4) issue invalidation and poll completion, (5) re-enable/restart.
  For buffer/mapping reclamation, never reuse/free memory until the same drain completes; invalidation alone
  does not guarantee no in-flight access to the old PA. Tests cover in-flight old mapping completion, new
  mapping only after drain+invalidation, and no write to reclaimed sentinel after drain.
- **Migration completes in Phase 3:** ISP, LDC and SIP (HSM ABI) are all migrated to the common fabric/legacy
  adapter in this phase, preserving Functional behavior and golden/KAT vectors; remove their per-IP DMA
  `dma_delay()` when fabric owns DMA timing (no double count). Phase 6 therefore does not re-do this migration.
- **Phase 5.5 gate:** after Phase 5 DRAM controller, the bootable vertical slice
  (`21-hybrid-soc-phase5.5-bootable-slice.md`) must pass before Phase 6+; Phase 3 must leave the fabric path
  ready for that slice (QemuRamBackend route, IRQ, reset/cancel).

## Fabric behavior

- Pipeline: operate strictly in the canonical 9-stage order above; Phase 3 installs stage-2 firewall hook
  (default ALLOW) and stages-3/4 SMMU hook (default BYPASS identity per 4 KiB segment) that Phase 4 replaces.
- Address decode via `SocAddressMap` in stage 5 after translation; unmapped → defined address error, no side
  effect; 40-bit model address.
- Burst splitter: default max burst 256 B, beat 16 B, max 16 beats; split after stage-6 physical region/target
  split; never cross a 4 KiB, region or target boundary.
- Bounded queues: per-master outstanding 4 (hard max 16), per-master queue 16, per-target outstanding 8,
  total fabric queue 256; queue-full returns explicit `QUEUE_FULL` in non-blocking mode or blocks in timed
  blocking mode; no unbounded fan-out.
- Per-target WRR arbitration: weights 1–8 default 1; one burst per grant; round-robin pointer advance; optional
  age boost threshold; deterministic for identical schedule; independent targets progress independently.
- Timing (all components explicitly in ns; `sc_time` conversion only via documented ns→sc_time helper):
  `T_request_ns = T_ingress_ns + T_translation_ns + T_queue_wait_ns + T_arbitration_ns + T_fabric_transfer_ns
  + T_target_service_ns + T_response_ns`, where `T_translation_ns` includes explicit
  `T_page_walk_ns` on TLB miss (zero on TLB hit) and
  `T_fabric_transfer_ns = setup_latency_ns + ceil(burst_bytes * 1e9 / fabric_link_bytes_per_second)`.
  `burst_bytes` is bytes, `fabric_link_bytes_per_second` is NoC/link bytes/s (not DRAM bandwidth),
  `setup_latency_ns` is ns; result is integer ns. `T_target_service_ns` is owned once by the selected target
  (for DRAM the Phase 5 controller's ACT/PRE/scheduling/DRAM-burst time); fabric does not add DRAM burst time.
- Ordering: `DEVICE_STRICT` per-master order; ordered writes to same target preserve order; partial multi-burst
  writes report completed bytes/bursts, no rollback; atomics/exclusives unsupported (explicit error).
- Profiles: Functional keeps zero modeled time and validates address/security, may bypass arbitration; Timed
  uses fabric timing; once fabric owns DMA timing, remove per-IP `dma_delay()` for converted IPs (no double
  count). Register/processing timing stays in IP until IP migration.

## Files

**Add:**
```text
include/common/soc_types.h (or extend Phase 1 enums)
include/interconnect/dma_attributes.h
include/interconnect/dma_payload.h        # refcounted/owned transaction payload handle
include/interconnect/dma_initiator.h
include/interconnect/burst_splitter.h     src/interconnect/burst_splitter.cpp
include/interconnect/address_decoder.h    src/interconnect/address_decoder.cpp
include/interconnect/post_translation_policy.h  # stage-6 hook, default ALLOW
include/interconnect/arbitration_policy.h src/interconnect/arbitration_policy.cpp
include/interconnect/soc_fabric.h         src/interconnect/soc_fabric.cpp
include/interconnect/dma_fabric.h         src/interconnect/dma_fabric.cpp
include/interconnect/legacy_dma_adapter.h src/interconnect/legacy_dma_adapter.cpp
tests/fabric/test_fabric.cpp
docs/architecture/dma-fabric-contract.md
docs/architecture/dma-routing-ownership.md   # path/owner table + decision D3 evidence
```

**Modify:** `src/platform/autovsoc_top.cpp` (construct Fabric/MemoryService), `include/infrastructure/
soc_config.*` (fabric params), `Makefile`, docs/verification. Migrate IPs one-by-one only after legacy
adapter works and QWP-4 pre-translated route passes: `ips/isp`, `ips/ldc`, `ips/sip` (remove only their DMA
`dma_delay()` when fabric timing owns it).

## Tasks

1. Define transaction attributes/extension + `DmaPayloadHandle` with exact lifetime contract; unit test
   clone/copy, enqueue→release, shared split slices, validation.
2. Implement canonical stage order hooks (stages 2 firewall default ALLOW, stages 3/4 SMMU default BYPASS
   4 KiB identity, **stage-6 `PostTranslationPolicy` hook default ALLOW**), AddressDecoder (stage 5),
   physical region/target segmenter (stage 6), BurstSplitter (stage 7) over `SocAddressMap`.
3. Implement per-master ingress/validation (stage 1), per-target queues/WRR/age boost/backpressure
   (stage 8), explicit ordering/partial/error semantics, and per-master outstanding/quiesce/drain status API.
4. Implement `FabricTimingConfig` with explicit `_ns` units (including formula
   `T_fabric_transfer_ns = setup_latency_ns + ceil(burst_bytes * 1e9 / fabric_link_bytes_per_second)` and
   `T_page_walk_ns` slot), queue/service accounting with single-owned `T_target_service_ns`; trace/counters
   (bytes/bursts/wait/starvation).
5. Record decision D3 and QWP-4 status (separate QEMU work package; option A source proof/qtest or option B
   QWP code+qtest) before migration; document path/owner table in `dma-routing-ownership.md`.
6. Implement `LegacyDmaChannelAdapter`; keep ISP/LDC/SIP Functional behavior byte-identical.
7. Add synthetic masters (NPU/GPU/Ethernet/DMAC placeholders with no fake IP behavior) for contention tests.
8. Add generation cancellation and partial-completion accounting; reset-cancel tests.
9. Migrate ISP first, then LDC, then SIP/HSM to fabric after QWP-4 passes; verify golden/KAT byte-identical,
   no double timing; migration completes in Phase 3; update docs/routing-ownership table.

## Tests (mandatory fabric matrix)

- Canonical pipeline order test: hooks/observers verify stages 1→2→3→4→5→6→7→8→9 in exact order, including
  default Phase 3 ALLOW/BYPASS hooks; no stage reorder.
- Address decode mapped regions; unmapped access returns address error with no side effect.
- Overlap detection before elaboration; range-overflow safe rejection.
- Burst splitting larger than burst max; 4 KiB boundary split; region/target boundary split; beat/burst count
  correctness; no burst crosses a page/region/target.
- Timing units/ownership tests: formula with known `burst_bytes`/`fabric_link_bytes_per_second`/
  `setup_latency_ns` equals integer ns (e.g. 256 B at 8 GB/s link + 10 ns = 10 + ceil(32 ns)=42 ns); all
  terms `_ns`; `T_page_walk_ns` zero on TLB hit and counted once on miss; DRAM target's ACT/PRE/row/burst
  time appears only in `T_target_service_ns` (mock target returns service time; verify request total counts it
  once and fabric transfer uses link bandwidth, not DRAM bandwidth); no double count with per-IP timing.
- Stage-6 hook test: `PostTranslationPolicy` invoked after stage-5 decode and before region/target split;
  default ALLOW; denying hook (mock PA-region policy) returns `PA_REGION_DENIED` with no target side effect.
- Quiesce/drain tests: per-master outstanding/quiesce status reaches zero after all completions; in-flight
  request with old mapping completes old target; reclamation sentinel shows no writes after drain; drain used
  before mapping change/reuse; invalidation alone does not cancel in-flight.
- Payload lifetime: enqueue then release caller handle; cancellation/reset with queued requests; no dangling
  pointer/double free; TLM extension clone/copy preserves request/generation identity.
- Error/partial/ordering: target fails on burst N (completed bytes/bursts exact, later bursts not issued);
  backend range rejection on a later segment after an earlier segment committed reports exact prior
  `bytes_completed`/bursts, explicit `ADDRESS_ERROR`, no rollback and no side effect for the rejected segment
  (Option B segment-level partial completion); `DEVICE_STRICT` per-master order preserved across splits;
  non-blocking queue-full explicit.
- Equal-weight WRR fairness (3–4 masters); weighted grant distribution; no starvation; QoS/age trace.
- Queue full (backpressure or explicit `QUEUE_FULL`); total queue bound; target contention increases wait;
  independent targets progress concurrently.
- Reset with queued requests/during modeled service: cancel, no stale completion/IRQ.
- Target backend error: accurate partial bytes/bursts; no silent success; trace correlation parent/child IDs.
- Legacy ISP/LDC/SIP regression + QEMU 37/37 with Functional profile; timed standalone tests assert fabric
  timing and no double count.

## Acceptance gate

- Mandatory fabric tests pass; 5 legacy standalone binaries + QEMU 37/37 pass.
- ISP/LDC/SIP use common fabric in timed mode; three synthetic masters contend deterministically.
- Functional profile behavior unchanged; no per-IP DMA delay counted alongside fabric delay.
- Canonical 9-stage pipeline order matches `20-hybrid-soc-integration-contracts.md` §4.2–4.3 and is tested;
  stage-2 firewall, stages-3/4 SMMU and stage-6 `PostTranslationPolicy` hooks are correctly placed for
  Phase 4 replacement; quiesce/drain status API tested.
- Timing ownership is single-owner: fabric link/setup/queue/WRR terms vs Phase 5 DRAM target-service term
  (ACT/PRE/scheduling/DRAM burst) tested with a mock DRAM target; no double count; Remote-Port transport
  delay follows Phase 0 policy.
- Decision D3 / QWP-4 (pre-translated route) recorded with QEMU source/qtest evidence before migration;
  migrated ISP/LDC/SIP path never re-enters QEMU fabric/SMMU master 2/3; path/owner table matches actual
  transactions.
- `DmaRequest`/`DmaBurst` use `DmaPayloadHandle` only (no raw `uint8_t *data`); lifetime tests pass.
- All timing formulas use explicit ns units and pass unit tests.
- Phase 3 docs/traceability updated (including `dma-routing-ownership.md`); Phase 4 entry: fabric + address
  map + security attributes ready. Phase 5.5 gate follows Phase 5.

## Risks / TBDs

- Buffer lifetime and TLM extension ownership must be designed before migration; avoid raw pointer escapes.
- QEMU `autovsoc-dma-fabric` currently owns QEMU-side routing for legacy master 2/3; SystemC fabric becomes
  owner for new SystemC masters; do not duplicate timing/arbitration across both.
- Keep legacy 32-bit DMA compatibility; new interfaces use `uint64_t` internally.
- No coherent/ACE/CHI claim; non-coherent default documented.
