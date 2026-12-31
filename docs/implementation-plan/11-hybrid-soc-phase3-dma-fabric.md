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
include/interconnect/dma_initiator.h
include/interconnect/burst_splitter.h     src/interconnect/burst_splitter.cpp
include/interconnect/address_decoder.h    src/interconnect/address_decoder.cpp
include/interconnect/arbitration_policy.h src/interconnect/arbitration_policy.cpp
include/interconnect/soc_fabric.h         src/interconnect/soc_fabric.cpp
include/interconnect/dma_fabric.h         src/interconnect/dma_fabric.cpp
include/interconnect/legacy_dma_adapter.h src/interconnect/legacy_dma_adapter.cpp
tests/fabric/test_fabric.cpp
docs/architecture/dma-fabric-contract.md
```

**Modify:** `src/platform/autovsoc_top.cpp` (construct Fabric/MemoryService), `include/infrastructure/
soc_config.*` (fabric params), `Makefile`, docs/verification. Migrate IPs one-by-one only after legacy
adapter works: `ips/isp`, `ips/ldc`, `ips/sip` (remove only their DMA `dma_delay()` when fabric timing owns it).

## Tasks

1. Define transaction attributes/extension + lifetime rules; unit test clone/copy and validation.
2. Implement BurstSplitter (max burst/beat/4 KiB rule) and AddressDecoder over `SocAddressMap`.
3. Implement per-master ingress, per-target queues, WRR + age boost, queue saturation policy.
4. Implement FabricTimingConfig and queue/service accounting; trace/counters (bytes/bursts/wait/starvation).
5. Implement `LegacyDmaChannelAdapter`; keep ISP/LDC/SIP Functional behavior byte-identical.
6. Add synthetic masters (NPU/GPU/Ethernet/DMAC placeholders with no fake IP behavior) for contention tests.
7. Add generation cancellation and partial-completion accounting; reset-cancel tests.
8. Migrate ISP first, then LDC, then SIP/HSM; verify no double timing; update docs.

## Tests (mandatory fabric matrix)

- Address decode mapped regions; unmapped access returns address error with no side effect.
- Overlap detection before elaboration; range-overflow safe rejection.
- Burst splitting larger than burst max; 4 KiB boundary split; beat/burst count correctness.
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
- Phase 3 docs/traceability updated; Phase 4 entry: fabric + address map + security attributes ready.

## Risks / TBDs

- Buffer lifetime and TLM extension ownership must be designed before migration; avoid raw pointer escapes.
- QEMU `autovsoc-dma-fabric` currently owns QEMU-side routing for legacy master 2/3; SystemC fabric becomes
  owner for new SystemC masters; do not duplicate timing/arbitration across both.
- Keep legacy 32-bit DMA compatibility; new interfaces use `uint64_t` internally.
- No coherent/ACE/CHI claim; non-coherent default documented.
