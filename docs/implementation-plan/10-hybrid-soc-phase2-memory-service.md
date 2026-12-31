# Hybrid SoC Phase 2 — Memory Service and address map

Status: planned (gated; not authorized until Phase 1 accepted)
Depends on: Phase 1 (`09-hybrid-soc-phase1-platform.md`) — SocConfig/SocAddressMap/DeviceRegistry/DmaMasterRegistry and AutoVSocTop skeleton green
Spec: `promts/autovsoc_hybrid_soc_hw_spec_v1.0.md` §6, §7, §16 Phase 2, Appendix B

## Goal

Introduce a common memory-target model and routing layer for SystemC initiators without breaking the
QEMU-backed memory path. Internal addresses become 64-bit while legacy IP DMA registers remain 32-bit.

## Baseline constraints

- Phase 1 memory mode is `qemu_direct`: QEMU owns CPU-visible DRAM/SRAM/ROM bytes; SystemC accesses QEMU
  memory through `RemoteMemory`/`MasterSecureMemory` (Remote-Port dev 20, master 0/2/3).
- Existing `SecureMemory` (`read/write` bool, 32-bit address) and `DmaChannel` remain compatibility APIs.
- Legacy MMIO ABI/DeviceMap unchanged; no CPU memory interception claim.
- New SystemC SRAM/memory regions must use actual free address ranges from Phase 1 `SocAddressMap` (not
  spec §7 proposal verbatim); overlapping QEMU regions (e.g. GPEX ECAM `0x4000_0000`) are rejected.

## Review corrections (plan review 2026-12-31) — mandatory Phase 2 scope

Plan review requires the memory model to be explicit about ownership/accessibility before adding targets
(contract `20-hybrid-soc-integration-contracts.md` §3, §6):

- **Memory accessibility matrix:** `docs/architecture/memory-ownership.md` reproduces and updates the matrix
  fields (`storage_owner`, `cpu_access`, `dma_access`, `backend`, `security_policy`, `reset_policy`,
  `mapping_owner`) for DRAM, Boot ROM, APP/Safety/SCP/SEC SRAMs, new SystemC System/Video/NPU/Display/Security/
  SAIL/SCP SRAMs, hardware-local SRAM, TCM, and DMA-only/test-only regions. Every `SocAddressMap` region
  carries these fields; `MemoryService` enforces `cpu_access`/`dma_access` policy and rejects access denied
  with no side effect.
- **No duplicate backing:** QEMU RAM/ROM remain the single authoritative storage for CPU-visible regions;
  `QemuRamBackend` is an adapter/proxy over RemoteMemory dev20, never a second copy. `BootRomTarget` is
  explicitly either (a) an adapter view over QEMU Boot ROM backing (no duplicate image; writes rejected) or
  (b) a SystemC-only test target at a distinct free address clearly marked not CPU-visible. Duplicate region
  backing is a startup validation error.
- **CPU-visible vs hardware-local vs DMA-only:** CPU visibility for new SystemC SRAMs requires an explicit
  QEMU memory proxy/mapping (coordinated QEMU change, not implemented here); by default new SystemC SRAMs are
  hardware-local/DMA-only and CPU access returns explicit denied/unmapped. Hardware-local SRAM is reachable
  only through owning IP registers/DMA or explicit later proxy window. TCM remains QEMU-owned (flat SRAM gap)
  until a Phase 9 ownership decision; Phase 2 does not invent a SystemC TCM.
- **DRAM size reconciliation:** QEMU `autovsoc-v1` default DRAM is 1 GiB; spec references 512 MiB. Manifest/config
  must equal the actual QEMU RAM size used by the harness (explicit `-m`/manifest agreement); `QemuRamBackend`
  validates range against the actual backend size and rejects beyond-end access (no silent wrap/truncation).
- **Multi-chunk backend failure semantics:** real RemoteMemory chunking (4096 B) uses a bool API; a failed
  chunk cannot report partial bytes inside that chunk. Tests must cover a cross-chunk transfer where an early
  chunk succeeds and a later chunk fails: `bytes_completed` reflects only fully completed chunks, error is
  explicit, no silent success, and the fabric layer later owns retry/abort policy. Document this limitation.

## Supplementary hardening (architecture-hardening review) — mandatory Phase 2 scope

1. **Address width vs backend capability (P1):**
   - Internal `MemoryTarget`/fabric/SMMU transaction interfaces remain **64-bit address** and model supports
     40-bit IOVA/PA; this is an address-model width, **not** a guarantee that a backend can reach 4 GiB+.
   - Current `RemoteMemory::xfer()` rejects addresses > `2^32-1` and transfers crossing the 4 GiB boundary.
     `QemuRamBackend` therefore validates every **segment/backend transaction presented to it** against the
     actual backend capability before side effects: `address + length` must not overflow and must remain
     within `[0, 4 GiB)` (and within configured QEMU RAM region/backend size). Use subtraction-based range
     checks; no truncation/modulo of high address bits. Violations return explicit `ADDRESS_ERROR` (mapped
     consistently to `DmaError`), before any chunk is issued; no partial bytes/side effect **for that
     rejected segment**.
   - **Option B — segment-level partial completion:** because DMA Fabric splits logical requests by IOVA/PA
     region/burst before reaching `QemuRamBackend`, a logical request may have earlier valid segments already
     committed before a later segment is rejected. No rollback is performed; `DmaResult.bytes_completed`/
     `bursts_completed` reflect actual committed segments/bursts, and the fabric stops dispatching further
     segments on first fault. The backend guarantee is *no side effect within the rejected segment*, not *no
     partial completion across the logical DMA request*. Request-wide preflight (Option A) is not required.
   - QEMU DRAM default `0x8000_0000` + 1 GiB fits below 4 GiB; that is a current configuration coincidence,
     not 40-bit backend support. Reaching QEMU RAM at/above 4 GiB or a segment crossing 4 GiB requires a
     separately proven backend/transport extension (new QWP/feature with tests); until then such segments are
     rejected.
   - `MemoryService`/config validation must reject or explicitly flag a QEMU-backed DMA region whose configured
     range exceeds the backend's 4 GiB capability; SystemC targets (SparseMemory/SRAM) may still use 64-bit
     addresses up to their bounded size (tested internally, clearly marked not QEMU-backed).
2. **CPU–DMA cache visibility contract (P1):**
   - `qemu_direct` makes no hardware cache-coherency claim. `DSB SY` orders visibility of CPU writes in the
     QEMU memory model but is **not** a cache clean/invalidate operation on real hardware; QEMU TCG does not
     model all hardware cache behavior. A passing visibility test must not be reported as proof of hardware
     cache coherency.
   - Two explicit modes are defined in `20-hybrid-soc-integration-contracts.md` §3.1:
     - **Simulation mode:** buffers/descriptors use the memory semantics provided by the QEMU backend; tests
       verify guest CPU writes are visible to SystemC DMA and DMA writes are visible to guest CPU reads.
     - **Hardware-oriented mode:** software must use non-cacheable mappings or explicit cache clean/invalidate
       operations before/after DMA for CPU–DMA shared buffers; the model records which cache-maintenance
       operations are modeled vs skipped.
   - Required visibility test sequence: (1) guest writes source/descriptor buffer, (2) guest triggers DMA,
     (3) DMA reads source and checks payload digest, (4) DMA writes destination, (5) guest reads/verifies
     output, (6) run manifest/report records cache-maintenance operations modeled/skipped and the profile
     mode. No coherency claim beyond the selected mode.
3. **Target-service timing ownership:** `MemoryService`/targets expose service time as a single
   `T_target_service_ns` value; timing inside a DRAM target (ACT/PRE/row-hit/read-write burst) is owned by the
   Phase 5 DRAM controller and must not be counted again by the Phase 3 fabric link-transfer term. See
   `20-hybrid-soc-integration-contracts.md` §4.4 and docs 11/13.

## Design

- `MemoryTarget` interface: accepts read/write transaction with 64-bit address, attributes
  (`logical_master_id`, `stream_id`, security/privilege, access type), returns status, bytes completed,
  optional latency/service metadata; validates range/permissions before side effects; reports partial progress.
- `SparseMemory`: paged/sparse byte-addressable target (page size 4 KiB default, bounded max size); no eager
  full-capacity allocation; zero-filled on first write; read of unwritten page returns zero; configurable
  read-only/executable/access policy.
- `BootRomTarget`: read-only target; writes return defined error without side effect.
- `SramTarget` / shared/local SRAM helpers: bounded size, optional owner/access policy; deterministic reset
  behavior (SRAM clearing follows reset-domain policy; DRAM bytes preserved).
- `QemuRamBackend`: `MemoryTarget` adapter around existing `RemoteMemory`/`MasterSecureMemory` preserving
  master_id routing 0/2/3 and 4096-byte chunking; range/null checks reused/subtraction-safe and additionally
  enforce the 4 GiB `RemoteMemory` backend limit/actual backend size before side effects (`ADDRESS_ERROR`,
  no truncation); per-chunk delay is not modeled here (fabric owns link timing, Phase 5 DRAM controller owns
  DRAM burst timing); byte accounting counts completed chunks.
- `MemoryService`: selects backing by resolved region/profile (`QemuRamBackend` for QEMU-backed DRAM/RAM,
  SystemC targets for new regions); routes via `SocAddressMap`; returns defined unmapped/range/permission
  errors and trace events; no implicit fallback from a SystemC target to QEMU RAM.
- `LegacyMemoryAdapter`: bridges existing `SecureMemory*`/`DmaChannel` to `MemoryService` without changing
  legacy IP behavior.
- Trace events: `MEM_READ/WRITE`, target, address, bytes, status, master; no payload data.

## Files

**Add:**
```text
include/memory/memory_target.h
include/memory/sparse_memory.h          src/memory/sparse_memory.cpp
include/memory/boot_rom.h              src/memory/boot_rom.cpp
include/memory/sram.h                  src/memory/sram.cpp
include/memory/qemu_ram_backend.h      src/memory/qemu_ram_backend.cpp
include/memory/memory_service.h        src/memory/memory_service.cpp
include/memory/legacy_memory_adapter.h
tests/memory/test_memory.cpp
docs/architecture/memory-service.md
docs/architecture/memory-ownership.md     # accessibility/ownership matrix enforcement
```

**Modify:** `include/infrastructure/soc_address_map.*` (region kind/owner metadata if needed),
`include/platform/autovsoc_top.h` / `src/platform/autovsoc_top.cpp` (construct MemoryService; legacy
devices keep QEMU backing), `Makefile` (sources + `test_memory` + .d), docs/verification traceability.

**Do not:** change legacy register maps, QEMU RAM ownership, or add CPU interception.

## Tasks

1. Define `MemoryTarget`, transaction request/result, error taxonomy mapping to legacy `DmaError`/result codes.
2. Implement `SparseMemory`, `BootRomTarget`, `SramTarget` with bounded allocation and range validation.
3. Implement `QemuRamBackend` over current `RemoteMemory`/`MasterSecureMemory`; preserve master 0/2/3 routing.
4. Implement `MemoryService` with address-map routing and trace/error reporting.
5. Add `LegacyMemoryAdapter`; wire legacy ISP/LDC/SIP unchanged (optional injection path, default remains exact).
6. Add memory/config validation tests and QEMU regression run.
7. Update docs/architecture/memory-service.md and requirements-to-tests.

## Tests

- `test_memory`: target range/unmapped/RO read-only rejects write with no side effect; sparse page allocation
  and cross-page transfer; 64-bit address >4 GiB internal target; bounded allocation; `MemoryService` routing
  from `SocAddressMap`; unmapped returns explicit error; permission/security deny.
- Same target tests run against `SimpleMemory`, `SparseMemory`, `QemuRamBackend` adapter (mock backend in unit
  tests, real QEMU via qtests).
- Accessibility matrix tests: CPU-visible QEMU regions route only to `QemuRamBackend`; new SystemC SRAMs
  reject CPU access unless explicitly mapped (none by default); hardware-local/DMA-only regions deny CPU;
  duplicate backing/contradictory policy rejected at startup; Boot ROM write rejected and no duplicate image;
  DRAM beyond backend size rejected; TCM remains QEMU-owned.
- Address-width/backend-capability tests (Option B): 64-bit internal target accepts >4 GiB for
  SparseMemory/SRAM within bounds; `QemuRamBackend` rejects a segment with address > `2^32-1`, crossing
  4 GiB, address+length overflow, or beyond configured QEMU RAM size with explicit `ADDRESS_ERROR` before any
  chunk/ side effect for that segment (no truncation, no partial bytes within rejected segment); a logical
  request with earlier valid committed segment + later rejected segment reports exact `bytes_completed` for
  the committed segment and explicit `ADDRESS_ERROR` for the rejected one (no rollback); `MemoryService`/config
  rejects or flags QEMU-backed DMA region >4 GiB; default 0x8000_0000+1 GiB works.
- Cache-visibility mode tests: Simulation mode guest-CPU write → SystemC DMA read payload/digest and DMA write
  → guest-CPU read/verify; Hardware-oriented mode records required non-cacheable/cache-maintenance operations
  as modeled or skipped (report fields); test explicitly does not claim hardware cache coherency.
- Backend failure tests: mock 4 KiB-chunked backend where chunk N succeeds and N+1 fails — `bytes_completed`
  counts only fully completed chunks, explicit error, no silent success; cross-chunk partial-progress trace.
- QEMU backend integration: existing `video-systemc*`, `secure-systemc*`, `all-systemc` pass unchanged; 37/37.
- Existing 5 standalone test binaries pass; legacy DMA 32-bit window behavior unchanged.

## Acceptance gate

- `test_memory` passes; all legacy standalone tests and QEMU qtests pass.
- Range/unmapped/RO/permission behavior pass; same functional tests across memory backends.
- 64-bit internal interfaces vs 32-bit/4 GiB `RemoteMemory` backend capability tested: >4 GiB segment on
  QemuRamBackend returns explicit `ADDRESS_ERROR` with no truncation/side effect for that segment; logical
  request partial completion across an earlier committed segment is reported exactly (Option B, no rollback);
  SystemC-only targets test 64-bit internally.
- CPU–DMA cache visibility modes documented/tested (Simulation vs Hardware-oriented); no hardware coherency
  claim; cache-maintenance operations modeled/skipped recorded.
- No CPU fabric claim; CPU RAM remains `qemu_direct` and documented.
- Phase 2 docs and traceability updated; Phase 3 entry: MemoryService + fabric interfaces ready.

## Risks / TBD

- Address placement for new SystemC SRAMs conflicts with spec §7 vs actual QEMU map; Phase 1 map must decide
  free ranges and whether CPU visibility requires coordinated QEMU change.
- `QemuRamBackend` cannot report partial bytes inside a failed 4 KiB RemoteMemory chunk (bool API).
- DRAM/SRAM ownership remains QEMU until Phase 5; MemoryService must not create a second copy of QEMU RAM.
