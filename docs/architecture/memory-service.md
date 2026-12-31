# MemoryService and memory targets (Phase 2)

Status: implemented Phase 2 (2027-01-01). Legacy ABI and QEMU RAM ownership unchanged; `qemu_direct` CPU
bypass remains.

## Layers

- `MemoryTarget` (`include/memory/memory_target.h`): 64-bit request/result interface with attributes
  (`logical_master_id`, `stream_id`, initiator `Cpu/Dma`, security, privilege), explicit error enum
  (`Unmapped`, `AddressError`, `NullBuffer`, `PermissionDenied`, `ReadOnly`, `LimitExceeded`, `Unsupported`,
  `BackendError`) and `bytes_completed`/`chunks_completed`/`service_time_ns` result fields.
- `SparseMemory`: lazy 4 KiB paged target for 64-bit internal regions; reads of unwritten pages return zero;
  bounded `max_allocated_bytes`; optional read-only/executable policy; `reset()` clears allocated pages.
- `SramTarget`: bounded contiguous SRAM target; optional read-only and clear-on-reset behavior.
- `BootRomTarget`: read-only adapter view over QEMU-backed `SecureMemory`; no image copy; writes return
  `ReadOnly` without side effects.
- `QemuRamBackend`: adapter over a legacy `SecureMemory` (e.g. `RemoteMemory`/`MasterSecureMemory`) preserving
  master 0/2/3 routing and 4096-byte chunking. It pre-validates each presented segment (`address+length`
  overflow, configured region, `<4 GiB` `RemoteMemory` backend limit) before issuing any chunk; violations return
  `AddressError` with zero bytes/side effect for that segment. Only fully completed chunks count in
  `bytes_completed`; a failed chunk returns `BackendError` without reporting partial bytes inside that chunk.
- `MemoryService`: routes requests through `SocAddressMap` (no implicit fallback to QEMU RAM), enforces
  `cpu_access`/`dma_access` and `security_policy` before target access, rejects region-crossing requests with
  `AddressError`, and emits `MEM_READ`/`MEM_WRITE` trace events (target, master/stream IDs, addr, bytes, error;
  no payload). `validate()` checks QEMU-backed regions fit the 4 GiB capability and the cache mode is valid.
- `LegacyMemoryAdapter`: bridges the existing 32-bit `SecureMemory` API to `MemoryService`; default legacy
  IP/bridge paths remain on `RemoteMemory`/`MasterSecureMemory` unchanged.

## Address width, partial completion, cache visibility

- Internal interfaces support 64-bit addresses / 40-bit model space; QEMU-backed regions remain limited to
  `<4 GiB` until a backend/transport extension is separately proven. QEMU RAM default `0x8000_0000` + 1 GiB fits
  below that limit.
- **Option B segment-level partial completion:** the guarantee is no side effect within the rejected segment;
  earlier valid segments of a logical request may remain committed, `bytes_completed` reflects only completed
  chunks/segments, and no rollback is performed.
- Cache visibility modes are recorded by `MemoryService` from `SocConfig.cache_visibility_mode`:
  - `simulation`: CPU–DMA visibility uses QEMU backend memory semantics.
  - `hardware_oriented`: software must use non-cacheable mappings or explicit cache clean/invalidate; the model
    records that these operations are not modeled and makes no hardware coherency claim.
- Target service time is exposed as `service_time_ns` (0 for these Phase 2 targets); Phase 5 DRAM controller
  owns DRAM ACT/PRE/scheduling/burst timing, counted once in the fabric's `T_target_service_ns`.

## Tests / evidence

`tests/memory/test_memory.cpp` (`build/test_memory`) covers:
- sparse lazy allocation, cross-page and 64-bit >4 GiB access, read-only, bounded allocation partial progress;
- SRAM write/read/reset/read-only; Boot ROM read-only adapter;
- QEMU backend chunking/cross-chunk success, multi-chunk failure byte accounting, >4 GiB/cross-4 GiB/overflow/range
  rejection before side effects, and Option B sequential valid+rejected segment behavior;
- MemoryService CPU/DMA policy, secure policy, unmapped/boundary/null checks, duplicate attach rejection,
  cache-visibility mode/policy strings and CPU→DMA→CPU visibility sequence;
- LegacyMemoryAdapter 32-bit bridge and `DmaError` mapping.

Run: `make clean && make -j4 test` (WSL) plus full QEMU qtests `37/37`.

## Limitations

- `RemoteMemory` bool API cannot report partial bytes inside a failed 4 KiB chunk.
- No CPU memory interception; CPU RAM/fetch still bypasses SystemC.
- No DRAM timing/arbitration yet (Phase 5); no CPU-visible new SystemC SRAM proxy (QWP-5 deferred).
- `BootRomTarget` is an adapter view; standalone SystemC-only ROM test targets must use a distinct free
  address and be explicitly marked non-CPU-visible.
