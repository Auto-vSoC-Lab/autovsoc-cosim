# Phase 1 platform skeleton report

Status: Phase 1 implementation 2027-01-01. Branch `feature/hybrid-soc-phase0` based on `origin/main` (`86737ec`)
with architecture baseline (`c6b62c8`), Phase 0 evidence (`433bb09`, `7532fcc`) and time-sync scheduler fix
(`2cabe2c`). No QEMU source edits.

## Implemented deliverables

- `include/common/soc_types.h` — shared region/owner/access/security enums.
- `include/infrastructure/soc_address_map.{h,cpp}` — immutable address map from
  `configs/soc_address_map.json`; uniqueness, 40-bit range, power-of-two alignment, overlap, backend-limit and
  ownership/access validation; legacy DeviceMap check; deterministic dump.
- `include/infrastructure/{device_registry,clock_domain_registry,power_domain_registry,irq_router,irq_aggregator}.{h,cpp}`
  — unique registries, reserved legacy IDs 1–6/20/90/500, new group ranges 100–199/200–299/300–399,
  9 clock domains, power transition table, 8 legacy IRQ sources and QWP-2-gated new wires.
- `include/infrastructure/{proxy_manifest,control_client,soc_config_loader,mini_json}.{h,cpp}` — manifest
  reference validation (`region_id` only, rejects `mmio_base`/`mmio_size`), execution/reset control client
  returning explicit `UNSUPPORTED` until QWP-3, strict JSON config loader/presets, QWP/power separation.
- `include/bridge/processor_domain.{h,cpp}` — APP/SAIL/Security/SCP descriptors with TCG/capability gaps.
- `include/platform/autovsoc_top.{h,cpp}` — composition root/validated static platform model (legacy
  `cosim_top.cpp` bridge wiring preserved; see limitation below).
- `configs/soc_address_map.json`, `configs/ip_manifest.json`, presets
  `compact/video_validation/fabric_stress/security_validation.json`.
- `tools/socmap_gen.py` + `include/infrastructure/soc_address_map_generated.h` — single-manifest generator and
  CI drift check (`QEMU_CHECKOUT`/`--qemu-src`, no hard-coded developer path); validates against pinned QEMU
  `autovsoc-v1.h` constants and legacy `DeviceMap`.
- `tests/platform/test_platform.cpp`, `tests/platform/test_manifest_drift.cpp`; Makefile targets
  `test_platform`, `test_manifest_drift`, `check-manifests`.

## Verification

- `make clean && make -j4 test` in WSL: 7 standalone binaries pass (`test_common`, `test_secure`, `test_isp`,
  `test_ldc`, `test_sip`, `test_platform`, `test_manifest_drift`).
- `QEMU_CHECKOUT=/home/duoq/autovsoc-src python3 tools/socmap_gen.py --check --require-qemu`: manifests and
  generated SystemC header match; QEMU checkout commit equals manifest baseline; legacy/QEMU bases checked.
- Rebuilt QEMU `v11.2.0-369-g2187f4bf45` + fresh `build/autovsoc-cosim`: full `autovsoc-v1-test` 37/37
  pass; timed async worker probe (non-blocking Remote-Port) passes with deterministic trace.

## Limitations / next gate

- AutoVSocTop/registries are unit-tested and validated; `cosim_top.cpp` still contains the legacy bridge top
  (non-blocking Remote-Port fix applied) rather than being reduced to a thin sc_main wrapper. Rewiring the
  legacy top through AutoVSocTop is deferred to avoid changing the QEMU-visible ABI before QWP integration.
- `ip_manifest.json` has no new proxy groups yet; new groups remain guest-invisible until QWP-1 passes.
- Phase 2+ remain unauthorized pending user review/acceptance; QWP-1/QWP-4 are mandatory before Phase 3
  migration/Phase 5.5.
