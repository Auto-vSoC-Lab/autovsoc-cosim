# Memory ownership and accessibility matrix (Phase 0)

Status: Phase 0 memory contract (2027-01-01). Every region carries `storage_owner`, `cpu_access`,
`dma_access`, `backend`, `security_policy`, `reset_policy`, `mapping_owner` in the address-map manifest.

| Region | Storage owner | CPU access (`qemu_direct`) | SystemC DMA access | Backend / policy | Reset / retention | Mapping owner |
|---|---|---|---|---|---|---|
| DRAM `0x8000_0000` (default 1 GiB) | QEMU RAM | Direct QEMU TCG | `QemuRamBackend`/RemoteMemory dev20; master route per plan §4 | Non-coherent; security per stream/firewall; backend limit `<4 GiB` | Preserve bytes on reset; controller state resets | QEMU machine + manifest; actual size must equal manifest/`-m` (no silent 512 MiB vs 1 GiB mismatch) |
| Boot ROM `0x0000_0000` 512 KiB | QEMU ROM (authoritative image) | Direct QEMU | Read via QemuRamBackend view; no duplicate image | Read-only/executable | Persistent | QEMU machine + manifest; `BootRomTarget` is an adapter view or SystemC-only test target at a distinct address |
| APP SRAM `0x0100_0000` 4 MiB | QEMU RAM | Direct QEMU (domain view) | QemuRamBackend if permitted | Domain/security policy | Per APP reset policy | QEMU machine + manifest |
| Safety SRAM `0x0200_0000` 2 MiB | QEMU RAM | Direct QEMU (safety view) | QemuRamBackend if permitted | Safety isolation | Per SAIL reset | QEMU machine + manifest |
| SCP SRAM `0x0300_0000` 1 MiB | QEMU RAM | Direct QEMU (SCP view) | QemuRamBackend if permitted | Domain policy | Per SCP reset | QEMU machine + manifest |
| SEC SRAM `0x0400_0000` 1 MiB / SEC ROM `0x0420_0000` | QEMU RAM/ROM | SEC view only; APP denied | QemuRamBackend if policy allows | Secure policy | Security reset zeroizes keys; SRAM policy explicit | QEMU machine + manifest |
| New SystemC System/Video/NPU/Display/Security/SAIL/SCP SRAMs | SystemC SparseMemory/SramTarget | Not CPU-visible by default; requires explicit QEMU memory proxy (QWP-5 deferred) or IP MMIO | SystemC DMA via fabric/SMMU | Owner/access policy configured | Reset/retention policy per domain | Phase 1 manifest; free ranges only (no GPEX ECAM overlap) |
| Hardware-local SRAM (NPU/ISP/Video/Display) | SystemC | Via owning IP registers/DMA or explicit proxy window | SystemC DMA | Local/owner policy | Per IP reset; retention explicit | Manifest + IP owner |
| TCM (M85 64+64 KiB target) | QEMU-owned baseline (flat 1 MiB SRAM gap) | CPU-local QEMU path | DMA policy explicit | CPU-local; no shared DMA unless configured | Per domain reset | Migration owner decision before Phase 9; one owner only |
| DMA-only/test-only regions | SystemC | No CPU path (explicitly denied) | SystemC DMA | Test/DMA policy | Explicit | Manifest; labelled non-CPU-visible |

## Rules and backend capability

- Boot ROM has one authoritative image; DRAM has one backing owner (`QemuRamBackend` is a view, not a copy);
  duplicate backing is a startup validation error. Every CPU-visible SystemC region needs an explicit
  mapping/bridge contract and QEMU test before claiming guest visibility.
- **Address width vs backend capability:** internal transactions are 64-bit/40-bit model addresses, but
  `RemoteMemory::xfer()` currently rejects addresses `>= 4 GiB` and crossings of 4 GiB. `QemuRamBackend`
  validates each segment/backend transaction before side effect and returns explicit `ADDRESS_ERROR` without
  truncation or side effect for that rejected segment; no request-wide preflight is guaranteed. Earlier valid
  segments of the same logical DMA request remain committed (Option B segment-level partial completion).
- **Cache visibility:** `qemu_direct` makes no hardware cache-coherency claim. `simulation` mode uses QEMU
  backend memory semantics; `hardware_oriented` mode requires non-cacheable mappings or explicit cache
  clean/invalidate and records operations modeled vs skipped. `DSB SY` is not cache maintenance.
- SparseMemory/SRAM internal targets may use 64-bit addresses within their bounded size and are clearly
  marked not QEMU-backed.

## Phase 2 enforcement

`MemoryService` (`include/memory/memory_service.h`) resolves each request through `SocAddressMap` and enforces
the `cpu_access`/`dma_access` and `security_policy` fields before calling a target; unknown/unbacked regions
return `Unmapped`, policy violations `PermissionDenied`/`ReadOnly`, and region-crossing requests
`AddressError` with no side effect. Duplicate target attachment is rejected. `QemuRamBackend` enforces the
`<4 GiB` QEMU backend limit and per-segment preflight before chunks; `tests/memory/test_memory.cpp` covers
these rules, Option B segment partial completion, cache-visibility mode reporting and legacy adapter mapping.
See `memory-service.md`.
