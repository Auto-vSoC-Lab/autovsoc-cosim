# Hybrid SoC Phase 1 — Platform skeleton and configuration

Status: planned (blocked until Phase 0 docs and rebuilt-QEMU evidence are accepted)
Depends on: Phase 0 (`08-hybrid-soc-phase0-feasibility.md`) acceptance; baseline 45704fc + hybrid audit
Controlling spec: `promts/autovsoc_hybrid_soc_hw_spec_v1.0.md` §16 Phase 1, §15.2–15.3, Appendix B

## Goal

Establish the composition root and validated static platform model without implementing new accelerator IP:

- typed compact configuration + presets + validation + dump;
- immutable SoC address map (actual QEMU/legacy bases, overlap/range checks);
- unique device, logical-master/StreamID, clock, reset, power and IRQ registries;
- processor-domain backend abstraction with capability manifest (descriptive only; no fake execution);
- composition-only `AutoVSocTop` wiring existing legacy devices through current adapters;
- tests, docs/traceability; keep all existing ABI/tests/QEMU qtests green.

## Decisions inherited from Phase 0

- **Memory mode = `qemu_direct`**: CPU RAM traffic bypasses SystemC; SystemC DMA remains RemotePort-backed via
  `RemoteMemory`/`MasterSecureMemory`. No SystemC memory target/DRAM model in Phase 1.
- **Legacy ABI frozen**: device IDs 1..6/20/90/500, MMIO bases/sizes, register offsets, IRQ wires 0..7, reset
  device IDs 1..6, DMA routing keys 0/2/3 and Functional profile behavior remain exact.
- **Address map source of truth**: QEMU `include/hw/arm/autovsoc/autovsoc-v1.h` + legacy `DeviceMap`; do not adopt
  spec §7 proposed windows where they conflict (see `07-hybrid-soc-overview.md` §4).
- **Namespace separation**: `logical_master_id` (spec 0..14), `stream_id` (e.g. ISP 0x010, LDC 0x011) and
  `qemu_remote_port_master_id` (legacy 0/2/3) are separate fields/tables.
- **No duplicate timing/ownership**: no new fabric/SMMU/memory model; existing per-IP timing remains until Phase 3.
- **No vendor CPU claims**: ProcessorDomain descriptors carry exact QEMU TCG model names and documented gaps
  (A720AE/R52/M85 caveats, M85 PACBTI/caches, flat SRAM vs TCM).

## Review corrections (plan review 2026-12-31) — mandatory Phase 1 scope

Plan review requires Phase 1 to model the QEMU↔SystemC boundary explicitly rather than deferring all of it to
later phases. See `20-hybrid-soc-integration-contracts.md` §1, §3, §6.

- **Generic MMIO proxy/device-registration contract (manifest-driven):** add a config/manifest schema
  (`configs/ip_manifest.json`) declaring SystemC device groups
  `{group_id, name, rp_device_id, region_id, owner, irq_aggregator_id, reset_domain, qtest_group}`
  and the generic proxy descriptor consumed by QEMU's `autovsoc-rport` proxy registration. **`region_id`
  references `configs/soc_address_map.json`; `ip_manifest.json` must not contain `mmio_base`/`mmio_size` or
  any duplicate numeric aperture fields** (schema/generator rejects them). Phase 1 defines, validates and dumps
  the SystemC-side contract only; QEMU-side implementation is separate **QWP-1** in the QEMU fork
  (`20-hybrid-soc-integration-contracts.md` §1.7), not a Phase 0/1 cosim source change and not a Phase 5.5
  implicit change. Phase 1 makes **no QEMU source edits**. `qtest_group` records the owning QWP test split:
  QWP-1 covers generic proxy/MMIO/IP-local IRQ status-W1C registers; QWP-2 owns new IRQ wire delivery; QWP-3
  owns CPU execution/reset control; legacy dev 90 reset and dev 500 IRQ do not require QWP-2/3.
- **MMIO access-width contract (P0-1):** new SystemC groups use explicit **32-bit LOW/HIGH register pairs**
  per doc 20 §1.1.1: aligned 32-bit transport (legacy bridge's 4-byte-only behavior unchanged), guest-visible
  64-bit accesses handled by QWP-1 splitting into two aligned 32-bit Remote-Port transactions LOW→HIGH with
  requester_id; little-endian, ordinary writes update addressed half, commit-on-HIGH registers commit
  atomically on HIGH write, LOW read latches per-requester HIGH snapshot; 8/16-bit or unaligned accesses
  explicit error. Multi-CPU staging/snapshot is per `(requester_id, register)`; incomplete pairs are discarded
  with no side effect on next access/other register, and HIGH without matching LOW is explicit
  `INCOMPLETE_PAIR` error (no cross-requester mix). Phase 1 validates manifests/proxy descriptors declare
  requester_id/access-width capability per doc 20 §1.1.2 (16-bit distinct per vCPU; capability-negotiated
  transport; legacy fallback requester 0 without multi-CPU isolation claim) and adds proxy-mock contract tests
  for 32-bit, 64-bit guest, multi-requester interleaving and incomplete-pair cases; real QEMU guest access
  (two APP vCPUs distinct requester IDs, split pair same ID, capability present/absent) is verified by
  QWP-1 qtest.
- **Device ID allocation namespace:** codify reserved legacy Remote-Port IDs (1–6, 20, 90, 500) in
  `DeviceRegistry`/manifest; new SystemC device groups allocate from fixed ranges: 100–199 IP proxy groups,
  200–299 control endpoints, 300–399 IRQ wire/aggregator devices, 400–499 reserved; no collision, and a
  JSON/header drift test against QEMU device IDs.
- **IRQ aggregator / wire expansion contract:** Phase 1 models an IRQ source registry and an aggregator
  mapping SystemC IRQ sources → legacy 8 wires or new manifest-defined wire groups; keeps 8-wire mapping
  exact; new guest-deliverable wires require **QWP-2** (QEMU generic wires device + mapping qtest) and are
  marked unavailable/dumped until QWP-2 passes. If no new wires are used, fault/completion status may be
  polled (no QWP-2 requirement). No silent IRQ aliasing/drop.
- **SystemC → QEMU CPU execution-state / reset control (power domains separate):** define a
  transport-neutral control client interface for execution/reset actions (`RESET_ASSERT`, `RESET_RELEASE`,
  `HALT`, `STOP`, `DEBUG_SNAPSHOT`, correlation ID, response/error, timeout, no fake success) and dump its
  enabled/disabled status. `POWER_STATE_REQUEST` is not sent to QEMU; SystemC `PowerDomainRegistry` owns
  power-domain state. Backing QEMU endpoint is **QWP-3** (only required for SystemC-controlled CPU
  execution/reset actions); calls return explicit `UNSUPPORTED` until QWP-3 passes. Legacy dev 90 reset remains
  the only working reset path. QEMU `HALT`/`RESET` must never be reported as hardware power removal or
  retention loss unless separately modeled and tested.
- **Versioned address-map manifest + QEMU drift check (single method, P1-3):** `SocAddressMap` consumes the
  generated SystemC header `include/infrastructure/soc_address_map_generated.h` from `tools/socmap_gen.py`
  over the single numeric authority `configs/soc_address_map.json`; the same generator resolves
  `ip_manifest.json` `region_id` references and emits QEMU `autovsoc-v1-map.h` (QWP-1). Manifest has
  `schema_version`, `manifest_version`, `qemu_compat.baseline_commit/min_commit/qemu_constants_header` and
  content hash. Automated CI drift test regenerates/diffs both headers against **a pinned QEMU checkout
  supplied via CI/env/CLI** (`QEMU_CHECKOUT`/`--qemu-src`; verify checkout commit equals the manifest baseline/
  recorded QWP commit; no hard-coded developer filesystem paths in scripts), compares QEMU `autovsoc-v1.h`
  baseline constants and legacy `DeviceMap`, rejects schema/version drift, unresolved region IDs, and duplicate
  `mmio_base`/`mmio_size` in `ip_manifest.json`. DRAM size in manifest must match actual QEMU RAM size (no
  silent 512 MiB vs 1 GiB mismatch; explicit `-m`/manifest agreement). Manifest region metadata records the
  backend address capability/limit; QEMU-backed regions/DMA apertures exceeding the current `<4 GiB`
  `RemoteMemory` capability are rejected or explicitly flagged (no silent truncation; 64-bit internal
  address model does not imply >4 GiB backend support).
- **Memory ownership/accessibility schema:** `SocAddressMap` region entries include the fields required by
  the matrix in contract §3 (`storage_owner`, `cpu_access`, `dma_access`, `backend`, `security_policy`,
  `reset_policy`, `mapping_owner`); validation rejects contradictory owner/access combinations (e.g.
  CPU-visible SystemC SRAM with no QEMU mapping; duplicate DRAM/boot-ROM backing).
- **No QEMU-visible claim for new SystemC devices** until the relevant QWP (QWP-1 proxy group, QWP-2 IRQ
  wires, QWP-3 control) is implemented and qtest-proven in the QEMU fork; legacy devices 1–6/20/90/500 remain
  usable without QWP changes. Phase 1 does not edit QEMU source.

## Proposed design

### Configuration and presets

- Extend `SocConfig` with compact-profile fields mirroring spec §15.3: `platform_preset`, `cpu_domains`
  (app/sail/security/scp backend/arch/model/cores), `memory` (dram_bytes/controller_count/channels/banks),
  `fabric` (mode/max_burst_bytes/max_outstanding/queue_depth/arbiter), `smmu` (profile/page_size),
  `video` (camera_inputs/max_width/max_height/fps), `npu` (lanes/local_sram), `trace` (enabled/filters).
  Keep existing `profile`, `dma_chunk`, IP limits and `from_env()` backward compatible.
- Presets: `compact` (default), `video_validation`, `fabric_stress`, `security_validation`; optional
  `reference_scale`. `configs/*.json` + small strict JSON-subset parser (no new external dependency) or generated
  C++ config; effective config deterministic and dumpable.
- `--dump-config`, `--dump-device-map`, `--dump-master-map` options (preserve `autovsoc-cosim <socket>` launch).

### Registries

- `SocAddressMap`: immutable after elaboration; region `{id, name, base, size, kind(ROM/RAM/MMIO/DEVICE/PERIPH),
  owner, access, master?}`; 40-bit width; alignment/range/overflow validation; overlap rejection. Seed legacy
  regions from `DeviceMap` and validate against QEMU header constants; include actual QEMU-native regions as
  QEMU-owned entries so overlap with new SystemC regions is caught (e.g. GPEX ECAM vs proposed System SRAM).
- `DeviceRegistry`: unique device IDs/names/base/size; legacy entries from `DeviceMap`; ownership field
  (qemu/systemc/shared-contract) with one owner; validates target decode uniqueness.
- `DmaMasterRegistry` (extend existing): add spec §4.2 logical master/stream table with unique IDs and
  16-bit StreamIDs (`uint16_t`, canonical across DmaAttributes/INV_CMD/StreamTable/fault registers); keep
  legacy lookup API (`find_dma_master("system"/"isp"/"ldc")` → qemu_master_id 0/2/3) and explicit
  `qemu_remote_port_master_id` field; reject duplicate logical IDs/StreamIDs and unknown names.
- `ClockDomainRegistry`: 9 domains from spec §9.1 (metadata/defaults; no `sc_clock`/pin gating yet); validation
  unique names, non-negative periods, declared domain per timed IP.
- `PowerDomainRegistry`: `VDD`, `VDD_NPU`, `VDD_SAIL`, `VDD_SCP`; states `ON/RETENTION/OFF/TRANSITION/FAULT`;
  transition table/validation; Phase 1 is state registry only (no IP power gating yet).
- `ResetController` extension: add reset-domain registry (`RESET_POR/APP/VIDEO/NPU/SECURITY/SAIL/SCP/HSIO/DDR`)
  with callback registration and generation-safe semantics; keep legacy device-id `reset_module(1..6)` API and
  tests unchanged.
- `IrqRouter`: IRQ source registry (`source_id/name/target_domain/vector/level/edge/latch`) seeded with current
  8 legacy wires dev 500 order; validation unique IDs/targets; no GIC reimplementation.
- `ProcessorDomain` abstraction (`include/bridge/processor_domain.h`): `backend_kind` (`Qemu`/`ISS`/`FunctionalAgent`),
  arch profile, model name, core count, reset vector/boot image, memory/interrupt/debug bindings, capability
  manifest (architecture/extensions/ID registers/unsupported features). Registry contains APP/SAIL/SEC/SCP
  descriptors from Phase 0 matrix; operations not supported by the current single-process QEMU backend return
  explicit `UNSUPPORTED`/`NotImplemented`, never fake execution.

### Composition

- `include/platform/autovsoc_top.h`, `src/platform/autovsoc_top.cpp`: `AutoVSocTop` composition root holding
  `SocConfig`, `SocAddressMap`, registries, processor-domain registry and legacy devices/adapters
  (`RegTlmBridge`/`CtrlBridge`/`RemoteMemory` unchanged); `src/cosim_top.cpp` becomes thin `sc_main` preserving
  the existing executable name/launch and default Functional behavior.
- Configuration validation at startup (fail fast with deterministic diagnostic, exit non-zero):
  - address map overlap, misalignment, >40-bit / wrap, zero size; MMIO overlap with RAM/ROM/other device;
  - duplicate device/master/stream/clock/reset/power/IRQ IDs; unknown master/target;
  - `dram.controller_count == 0`; invalid DRAM size/address map fit; invalid burst/beat/queue values;
  - `cpu_domains.sail.backend=qemu` with unavailable model fails (current fork has `cortex-r52`, but check manifest);
  - `fabric.profile=architectural_fabric` rejected while CPU memory mode is `qemu_direct`;
  - power-off/clock state admission rules as registry policy (skeleton).
- Preserve legacy ABI: `DeviceMap` legacy entries and `RegTlmBridge` bases still exact; existing six proxies and
  IRQ/reset wiring unchanged.

## Files

**New (cosim repo):**

```text
include/common/soc_types.h
include/infrastructure/soc_address_map.h      src/infrastructure/soc_address_map.cpp
include/infrastructure/soc_address_map_generated.h   # generated; never hand-edited
tools/socmap_gen.py                           # manifest -> SystemC + QEMU generated headers
include/infrastructure/device_registry.h      src/infrastructure/device_registry.cpp
include/infrastructure/clock_domain_registry.h src/infrastructure/clock_domain_registry.cpp
include/infrastructure/power_domain_registry.h src/infrastructure/power_domain_registry.cpp
include/infrastructure/irq_router.h           src/infrastructure/irq_router.cpp
include/infrastructure/irq_aggregator.h       src/infrastructure/irq_aggregator.cpp
include/infrastructure/proxy_manifest.h       src/infrastructure/proxy_manifest.cpp
include/infrastructure/control_client.h       src/infrastructure/control_client.cpp
include/infrastructure/soc_config_loader.h    src/infrastructure/soc_config_loader.cpp
include/bridge/processor_domain.h             src/bridge/processor_domain.cpp
include/platform/autovsoc_top.h               src/platform/autovsoc_top.cpp
configs/soc_address_map.json
configs/ip_manifest.json
configs/compact.json
configs/video_validation.json
configs/fabric_stress.json
configs/security_validation.json
tests/platform/test_platform.cpp
tests/platform/test_manifest_drift.cpp
```

**Modified:**

```text
include/infrastructure/soc_config.h / src/infrastructure/soc_config.cpp
include/common/dma_master_registry.h
include/infrastructure/reset_controller.h / src/infrastructure/reset_controller.cpp
include/infrastructure/clock_domains.h
include/infrastructure/device_map.h
src/cosim_top.cpp                 # thin sc_main; preserves launch/ABI
Makefile                          # new sources, test_platform target/.d
README.md / docs/README.md / docs/architecture/*.md / docs/verification/requirements-to-tests.md
```

**No removal; no legacy ABI/header changes; no new IP models.**

## Tests

`build/test_platform` (added to `make test` and `.d` includes):

- Config: preset load/validation; env override; deterministic dump; rejects negative/trailing values, invalid
  burst/beat/queue/DRAM sizes, `controller_count=0`, unknown enum values.
- Address map: legacy regions match `DeviceMap`/QEMU constants; overlap/alignment/40-bit/overflow rejects;
  GPEX ECAM/System SRAM conflict detection; unmapped lookup returns defined error.
- Registries: unique device/logical-master/StreamID/clock/reset/power/IRQ IDs; duplicate/unknown reject; legacy
  `system`/`isp`/`ldc` qemu mapping 0/2/3 preserved; StreamID/legacy ID not aliased.
- Reset/clock/power/IRQ registries: legacy reset IDs 1..6 callbacks unchanged; domain reset callbacks fire in
  order; power transition table valid; 8 legacy IRQ wires mapped unchanged.
- ProcessorDomain: 4 domains with expected model/arch/backend/core counts; capability manifest includes TCG
  caveats; unsupported control returns explicit error (no fake execution).
- AutoVSocTop: startup rejects invalid config; dump output stable; legacy `DeviceMap`/bridge wiring regression.
- Integration contracts: manifest-driven proxy descriptors reference `region_id` and validate resolution to
  `soc_address_map.json` (base/size/alignment/ID/IRQ-mapping) and dump deterministically; `ip_manifest.json`
  entries containing `mmio_base`/`mmio_size` or unresolved/duplicate region IDs are rejected; duplicate/
  reserved/colliding device IDs rejected; reserved legacy IDs 1–6/20/90/500 cannot be reallocated; new group
  IDs validated unique.
- MMIO access-width contract tests (P0-1): proxy-mock/register-bank tests verify aligned 32-bit LOW/HIGH pair
  semantics (LOW write stages, HIGH commits side-effect once, little-endian, LOW read latches HIGH snapshot),
  guest 64-bit access split into two 32-bit LOW→HIGH transactions, 8/16-bit/unaligned rejection, per-requester
  staging/snapshot isolation with interleaved requester IDs, incomplete LOW discarded with no side effect,
  HIGH-without-LOW `INCOMPLETE_PAIR` error; legacy 4-byte ABI tests unchanged. Real QEMU guest 32/64-bit
  access verification is QWP-1 qtest (Phase 5.5).
- IRQ aggregator maps 8 legacy wires exactly and rejects/returns unavailable for unproven new wires; polling
  path (no new wires/QWP-2) is valid. Control client returns explicit `UNSUPPORTED` until QWP-3; tests verify
  QEMU `HALT`/`RESET` results are never labeled as power removal/retention and `POWER_STATE_REQUEST` stays in
  SystemC `PowerDomainRegistry`, not QEMU control.
- Address-map/QEMU drift test (P1-3): `make check-manifests --qemu-src "$QEMU_CHECKOUT"` (or env
  `QEMU_CHECKOUT`, no hard-coded developer path) verifies pinned QEMU checkout commit equals manifest
  `qemu_compat.baseline_commit`/recorded QWP commit, regenerates both generated headers from
  `configs/soc_address_map.json` (+ `ip_manifest.json` region references) and diffs checked-in artifacts;
  catches injected drift (changed base/size, wrong schema/manifest version/hash, missing/wrong env path or
  QEMU commit mismatch); compares pinned QEMU `autovsoc-v1.h` and legacy `DeviceMap` constants; checks
  manifest DRAM size equals actual QEMU RAM size; memory ownership schema rejects contradictory/duplicate
  backing and CPU-visible new SystemC regions without a QEMU mapping.
- QWP boundary: Phase 1 tests change/remove simulated QEMU endpoints and assert SystemC calls return explicit
  `UNSUPPORTED`/gated status; no Phase 1 test edits or requires QEMU source changes; new devices are not
  reported guest-visible until QWP gate passes (QWP-1 for new group/SMMU MMIO window).

Existing gates: `make clean && make -j4`, 5 existing test binaries, QEMU 37/37 qtests (rebuilt QEMU from Phase 0).

## Acceptance gate

- Clean build; all existing and new tests pass; QEMU 37/37 pass; legacy ABI bases/IDs/wires unchanged.
- Startup validation rejects every Appendix B invalid case; effective config deterministic/dumpable.
- Integration-contract artifacts (device-ID namespace, proxy/IRQ/control manifest contracts, 32-bit LOW/HIGH
  access-width contract with proxy-mock 32/64-bit tests, address-map single-manifest generator with
  `region_id`-only IP manifest + pinned-QEMU-checkout CI drift test using env/CLI paths, memory ownership/
  accessibility schema) implemented and tested; zero QEMU source edits in Phase 1; no new QEMU-visible device
  claimed without its QWP qtest pass; control endpoint returns explicit `UNSUPPORTED` until QWP-3 and never
  reports HALT/RESET as power removal; SystemC power-domain registry remains separate owner of power state.
- Phase 0 docs updated with Phase 1 results/limitations; no Phase 2 memory/fabric/SMMU implementation started.
- Stop after Phase 1 for architecture review; Phase 2 entry criteria: Phase 1 green, `qemu_direct` manifest
  recorded, Phase 0/1 docs accepted, decision on MemoryService/QemuRamBackend ownership.

## Risks

- Address-map conflicts (legacy vs proposed) could tempt a new map; explicitly do not move existing QEMU bases.
- Config JSON parser complexity: keep strict subset or generated C++ to avoid new dependency scope.
- ProcessorDomain control may be mistaken for actual multi-process control; keep descriptive/manifest-only and
  return explicit unsupported errors.
- QEMU native device ownership (CSI/DPU/OTP/GIC/PL080/etc.) must not be duplicated by new SystemC registries;
  Phase 1 only lists them as QEMU-owned entries.
