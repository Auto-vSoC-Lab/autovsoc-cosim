# Hybrid SoC Phase 3 — Shared DMA Fabric

Status: planned (gated; not authorized until Phase 2 accepted)
Depends on: Phase 2 (`10-hybrid-soc-phase2-memory-service.md`) + Phase 1 registries/address map
Spec: spec §4, §16 Phase 3, §14.2 mandatory fabric tests

## Goal

Replace isolated per-IP DMA timing with one shared SystemC transaction scheduler (transaction-accurate,
non-cycle-accurate) covering routing, burst splitting, queueing, arbitration and latency, while keeping
Functional profile unchanged and avoiding duplicate timing.

## Interfaces and contracts

- `DmaAttributes { uint16_t logical_master_id; uint32_t stream_id; uint32_t substream_id; SecurityState
  security; PrivilegeLevel privilege; uint8_t qos; AccessType access_type; MemoryAttribute memory_attr;
  uint32_t generation; }`
- `DmaRequest { uint64_t address; DmaCommand command; uint8_t *data; size_t length; DmaAttributes attributes;
  uint64_t request_id; uint64_t parent_request_id; ... }`
- `DmaResult { DmaError error; uint64_t bytes_completed; uint32_t bursts_completed; sc_time queue_wait;
  sc_time service_time; tlm_response_status response; }`
- Buffer lifetime policy must be explicit (borrowed-until-completion vs managed token); no dangling pointer.
- `DmaInitiator`/`DmaPort` IP-facing interface; `LegacyDmaChannelAdapter` wraps current `DmaChannel` for
  unmodified ISP/LDC/SIP.
- `SocTransaction`/TLM extension carries `logical_master_id`, `stream_id`, security/privilege/access/cache
  attributes, request/burst IDs, generation; implement/test `clone()`/`copy_from()`.
- Namespaces: logical master ID vs StreamID vs legacy Remote-Port master ID remain separate (Phase 1 registry).

## Review corrections (plan review 2026-12-31) — mandatory Phase 3 scope

Plan review requires the following before fabric is considered complete
(`20-hybrid-soc-integration-contracts.md` §4):

- **Managed transaction lifetime:** replace raw `uint8_t *data` ownership ambiguity with an explicit
  refcounted/owned payload handle (e.g. `std::shared_ptr<DmaPayload>` or fabric-owned buffer token with
  acquire/release semantics) used by queued/split/spawned bursts; caller may release after enqueue only if
  contract says so; no queued transaction holds a bare pointer past caller lifetime. TLM extension carries a
  stable request/burst ID and generation; test payload destruction/lifetime with queued requests and
  cancellation/reset. Document synchronous vs deferred completion ownership.
- **Backpressure, cancellation, partial progress, ordering, errors:** explicit non-blocking `QUEUE_FULL` and
  timed blocking path with bounded limits; cancel/reset with generation increments drops uncommitted work and
  emits no stale completion/IRQ; multi-burst partial completion reports exact completed bursts/bytes (no
  rollback); per-master ordering (`DEVICE_STRICT`) preserved across splits; target error stops further bursts
  and returns explicit error; test each matrix case.
- **Splitting rules:** split before **both** 4 KiB boundary and any `SocAddressMap` region/target boundary so
  no burst crosses regions/targets or pages; then obey max burst/beat/16-beat limits. Tests cover 4 KiB split
  and adjacent-region split with distinct target/permission results.
- **DMA routing / SMMU single-owner contract:** implement the path table in
  `20-hybrid-soc-integration-contracts.md` §4.1 and record the pre-translated QEMU route decision **D3**
  (option A `master_id=0` direct to QEMU `address_space_memory` vs option B new manifest master route) with
  QEMU source/qtest evidence before migrating ISP/LDC/SIP. Migrated SystemC-fabric masters must never use
  legacy QEMU fabric/SMMU master routes 2/3 (no double arbitration or double translation); if not validated,
  migration stays gated. QEMU-native masters remain QEMU-owned until coordinated owner transfer.
- **Migration completes in Phase 3:** ISP, LDC and SIP (HSM ABI) are all migrated to the common fabric/legacy
  adapter in this phase, preserving Functional behavior and golden/KAT vectors; remove their per-IP DMA
  `dma_delay()` when fabric owns DMA timing (no double count). Phase 6 therefore does not re-do this migration.
- **Phase 5.5 gate:** after Phase 5 DRAM controller, the bootable vertical slice
  (`21-hybrid-soc-phase5.5-bootable-slice.md`) must pass before Phase 6+; Phase 3 must leave the fabric path
  ready for that slice (QemuRamBackend route, IRQ, reset/cancel).

## Fabric behavior

- Address decode via `SocAddressMap`; unmapped → defined address error, no side effect; 40-bit model address.
- Burst splitter: default max burst 256 B, beat 16 B, max 16 beats; split before 4 KiB boundary; never cross.
- Bounded queues: per-master outstanding 4 (hard max 16), per-master queue 16, per-target outstanding 8,
  total fabric queue 256; queue-full returns explicit `QUEUE_FULL` in non-blocking mode or blocks in timed
  blocking mode; no unbounded fan-out.
- Per-target WRR arbitration: weights 1–8 default 1; one burst per grant; round-robin pointer advance; optional
  age boost threshold; deterministic for identical schedule; independent targets progress independently.
- Timing: `T_request = T_ingress + T_translation + T_queue_wait + T_arbitration + T_fabric_transfer +
  T_target_service + T_response`; `T_fabric_transfer = setup_ns + ceil(burst_bytes / bytes_per_sec)`.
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
adapter works: `ips/isp`, `ips/ldc`, `ips/sip` (remove only their DMA `dma_delay()` when fabric timing owns it).

## Tasks

1. Define transaction attributes/extension + refcounted payload handle/lifetime rules; unit test clone/copy,
   payload ownership, validation.
2. Implement BurstSplitter (region/target + 4 KiB + max burst/beat/16-beat) and AddressDecoder over
   `SocAddressMap`.
3. Implement per-master ingress, per-target queues, WRR + age boost, queue saturation policy, explicit
   ordering/partial/error semantics.
4. Implement FabricTimingConfig and queue/service accounting; trace/counters (bytes/bursts/wait/starvation).
5. Record decision D3 (pre-translated QEMU route) with QEMU source/qtest evidence; document path/owner table.
6. Implement `LegacyDmaChannelAdapter`; keep ISP/LDC/SIP Functional behavior byte-identical.
7. Add synthetic masters (NPU/GPU/Ethernet/DMAC placeholders with no fake IP behavior) for contention tests.
8. Add generation cancellation and partial-completion accounting; reset-cancel tests.
9. Migrate ISP first, then LDC, then SIP/HSM to fabric; verify golden/KAT byte-identical, no double timing;
   migration completes in Phase 3; update docs/routing-ownership table.

## Tests (mandatory fabric matrix)

- Address decode mapped regions; unmapped access returns address error with no side effect.
- Overlap detection before elaboration; range-overflow safe rejection.
- Burst splitting larger than burst max; 4 KiB boundary split; region/target boundary split; beat/burst count
  correctness; no burst crosses a region/target.
- Payload lifetime: enqueue then release caller handle; cancellation/reset with queued requests; no dangling
  pointer/double free; TLM extension clone/copy preserves request/generation identity.
- Error/partial/ordering: target fails on burst N (completed bytes/bursts exact, later bursts not issued);
  `DEVICE_STRICT` per-master order preserved across splits; non-blocking queue-full explicit.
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
- Decision D3 (pre-translated route) recorded with evidence; migrated ISP/LDC/SIP path never re-enters QEMU
  fabric/SMMU master 2/3; path/owner table matches actual transactions.
- Phase 3 docs/traceability updated (including `dma-routing-ownership.md`); Phase 4 entry: fabric + address
  map + security attributes ready. Phase 5.5 gate follows Phase 5.

## Risks / TBDs

- Buffer lifetime and TLM extension ownership must be designed before migration; avoid raw pointer escapes.
- QEMU `autovsoc-dma-fabric` currently owns QEMU-side routing for legacy master 2/3; SystemC fabric becomes
  owner for new SystemC masters; do not duplicate timing/arbitration across both.
- Keep legacy 32-bit DMA compatibility; new interfaces use `uint64_t` internally.
- No coherent/ACE/CHI claim; non-coherent default documented.
