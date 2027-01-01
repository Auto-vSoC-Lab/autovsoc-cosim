# DMA Fabric contract (Phase 3)

Status: implemented Phase 3 (2027-01-01). Transaction-accurate, non-cycle-accurate shared fabric;
Phase 3 installs fixed hook points for the canonical 9-stage pipeline.

## Interfaces

- `DmaAttributes`: 16-bit `logical_master_id`/`stream_id`, substream, security/privilege, QoS, access type,
  memory attribute, generation.
- `DmaPayloadHandle` (`std::shared_ptr<DmaPayload>`): refcounted/owned payload; `DmaRequest` carries handle +
  `payload_offset`/`length`; `DmaBurst` shares the same handle with its slice offset/length. Caller may release
  its handle after submit; no raw buffer pointer is stored in queued/split objects.
- `DmaFabricConfig`: max burst (256 B), beat (16 B), max beats (16), per-request burst admission bounds
  (`per_master_queue`, `per_target_outstanding`, `total_queue`), setup latency and link bandwidth
  (`fabric_link_bytes_per_second`). `per_master_outstanding` is currently not enforced (synchronous submit).
- `DmaFabric` owns `AddressDecoder`, `BurstSplitter`, `ArbitrationPolicy`, and optional hooks:
  - `DmaFirewallHook` — stage 2 pre-translation (Phase 3 default ALLOW);
  - `DmaSmmuHook` — stages 3/4 (Phase 3 default BYPASS identity per 4 KiB segment);
  - `PostTranslationPolicy` — stage 6 PA policy (Phase 3 default ALLOW; Phase 4 replaces);
  - stage observer callback for pipeline-order verification.
- `LegacyDmaChannelAdapter` aliases `LegacyMemoryAdapter` for legacy 32-bit IP injection; default legacy
  bridge/IP paths remain unchanged until QWP-4 migration.

## Pipeline order

`1` request validation → `2` firewall hook → `3` IOVA 4 KiB segmentation → `4` SMMU hook translation →
`5` physical decode via `SocAddressMap` → `6` `PostTranslationPolicy` → `7` burst/beat splitting
(4 KiB + region/target boundary + max burst/beat/16-beat) → `8` per-request per-target burst queues +
deterministic WRR primitive handshake → `9` `MemoryService` target access.

Stage 1 also derives effective `attributes.access_type` from `request.command` (`Write`→`Write`,
`Read`→`Read`); firewall, SMMU, post-policy and target accesses all see that same direction, so callers do
not need to set `access_type`.

`submit()` is synchronous per request: stage 8 builds per-target queues only for the bursts of that one
request (after stage-7 admission checks) and sequences its bursts. It does not model concurrent multi-master
contention or queue waiting. `ArbitrationPolicy` is a standalone deterministic WRR primitive exercised
directly by unit tests, not an end-to-end multi-master scheduler; `queue_wait_ns` is always `0`.

## Timing and errors

- `T_fabric_transfer_ns = setup_latency_ns + ceil(burst_bytes * 1e9 / link_bytes_per_second)`.
  `service_time_ns`/`target_service_ns` come from target results and are counted once; `queue_wait_ns` is
  always `0`; `total_ns = queue_wait_ns + fabric_transfer_ns + service_time_ns`.
- Per-request burst admission is checked before any target side effect; overflow returns `DmaError::QueueFull`.
- Target errors map to explicit `DmaError`; `bytes_completed`/`bursts_completed` count only fully completed
  bursts; first failure stops further bursts with no rollback of committed earlier bursts.
- Error mapping: `Unmapped`/`AddressError`/`LimitExceeded` → `RangeError`; policy/RO/unsupported →
  `ConfigError`; backend failure → `BusError`.

## Tests

`tests/fabric/test_fabric.cpp` (`build/test_fabric`): decode/unmapped/cross-boundary, burst splitting at
4 KiB/region/beat limits, payload lifetime after caller release, standalone `ArbitrationPolicy` WRR
equal/weighted fairness (direct unit test, not fabric contention), full 1→9 stage order,
firewall/post-policy denial with no target side effect, SMMU hook translation, command→`access_type`
derivation for hooks and target, queue-full before target, target backend partial-progress error accounting,
zero-length/null payload validation, and timing formula units.

## Phase 5.5 migration status

- `include/memory/fabric_secure_memory.h` adapts ISP/LDC/SIP `SecureMemory` DMA to the shared 9-stage
  `DmaFabric` (`isp` stream `0x010`, `ldc` `0x011`, `sip` `0x012`). Once the guest writes the SystemC SMMU
  MMIO block, all three IPs use `DmaFabric` → `SystemMmu` → `MemoryService`/`DramController` →
  `QemuRamBackend` over the QWP-4 `master_id=0` direct route. Before activation the legacy QEMU master 2/3
  path is preserved for legacy ABI qtests.
- QWP-4 qtest `qwp4-pretranslated-dma` denies all QEMU DMA-fabric masters and proves SystemC DMA still reaches
  QEMU guest RAM with zero QEMU fabric faults; guest firmware exercises the same path end-to-end.

## Limitations

- No cycle-accurate timing/coherency/ACE/CHI claim; no multi-QEMU coordination.
- Fabric queues are transaction-accurate/synchronous (no concurrent bank/backpressure model beyond bounded
  admission); DRAM concurrency remains the Phase 5 synchronous behavioral front-end limit.
- No integrated multi-master WRR/queue contention: `submit()` handles one request synchronously, stage 8 only
  sequences that request's bursts, `ArbitrationPolicy` is a standalone primitive tested directly,
  `per_master_outstanding` is not enforced, and `queue_wait_ns` is always `0`.
