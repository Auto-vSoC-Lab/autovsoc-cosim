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
  master_id routing 0/2/3 and 4096-byte chunking; range/null checks reused/subtraction-safe; per-chunk delay
  is not modeled here (fabric owns timing later); byte accounting counts completed chunks.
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
- QEMU backend integration: existing `video-systemc*`, `secure-systemc*`, `all-systemc` pass unchanged; 37/37.
- Existing 5 standalone test binaries pass; legacy DMA 32-bit window behavior unchanged.

## Acceptance gate

- `test_memory` passes; all legacy standalone tests and QEMU qtests pass.
- Range/unmapped/RO/permission behavior pass; same functional tests across memory backends.
- No CPU fabric claim; CPU RAM remains `qemu_direct` and documented.
- Phase 2 docs and traceability updated; Phase 3 entry: MemoryService + fabric interfaces ready.

## Risks / TBD

- Address placement for new SystemC SRAMs conflicts with spec §7 vs actual QEMU map; Phase 1 map must decide
  free ranges and whether CPU visibility requires coordinated QEMU change.
- `QemuRamBackend` cannot report partial bytes inside a failed 4 KiB RemoteMemory chunk (bool API).
- DRAM/SRAM ownership remains QEMU until Phase 5; MemoryService must not create a second copy of QEMU RAM.
