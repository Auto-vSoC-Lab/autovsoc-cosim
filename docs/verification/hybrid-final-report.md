# Hybrid SoC final verification report (Phase 11)

Status: **PASS for the reduced hybrid model scope** (2027-01-01). Every subsystem
listed below is implemented at the reduced scope documented in its IP spec or
explicitly listed as unsupported in `unsupported-features.md`. This is not a
claim of silicon fidelity, cycle accuracy, hardware coherency or vendor IP
compatibility.

## Provenance and environment

- cosim branch `main` / review-fix branch `fix/opus-review`; implementation commits `a56a32c`
  (Phase 5.5), `207d04e` (Phase 6), `442b29d` (Phase 7), `1ccfe9d` (Phase 8),
  `ceeae6f` (Phase 9), `5e40365` (Phase 10); Phase 11 and review-fix commits recorded in
  `release-manifest.md`.
- QEMU fork branch `master` / `feature/autovsoc-v1`, commit
  `ee0720727c8ff5ec3513a2de6a62d3997ad86e05` (QWP-1 + QWP-4 on
  `23090de879d4a3f96c4ae5e1c129612d643dd7d1`, guest sysctrl domain CPU reset via vCPU work
  queue, fail-closed unknown master_id for RAM/MMIO, generated map header, capability docs), built binary
  `v11.2.0-373-gee0720727c` (`qemu-system-aarch64`), clean source tree.
- cosim libremote-port fork commit `75ca81c2f67b392b4346306b381c0ff5c2a7597e`.
- SystemC 2.3.4-Accellera; GCC 13.3.0 (WSL Ubuntu 24.04 x86_64); AArch64
  firmware Arm GNU Toolchain 13.3.1; Python 3.12.3.
- Host environment: Windows 10 x64 + WSL Ubuntu 24.04 x86_64; build/test
  commands run in WSL with relative repo paths and `QEMU_BIN`/`AUTOVSOC_SC_BIN`
  env configuration (no hard-coded paths in test harness).

## Executed verification suites

| Suite | Command | Result |
|---|---|---|
| Clean build + all standalone tests | `make clean && make -j4 test` | **19/19 binaries pass** |
| Legacy + QWP + rport QEMU qtests | `QTEST_QEMU_BINARY=... AUTOVSOC_SC_BIN=... ./tests/qtest/autovsoc-v1-test` | **41/41 pass** (37 legacy + `qwp1-smmu-mmio`, `qwp1-cap-off-fallback`, `qwp4-pretranslated-dma`, `rport-unknown-master-id`) |
| Manifest generator drift | `QEMU_CHECKOUT=<qemu-src> python3 tools/socmap_gen.py --check --require-qemu`, `test_manifest_drift`, `python3 tests/platform/test_socmap_gen.py` | pass (system address-map hash/region count, QEMU release HEAD constants + generated map header, 7/7 Python release-check tests) |
| Phase 5.5 real AArch64 guest e2e | `python3 tests/e2e/test_hybrid_slice.py --repeat 15` | `functional: PASS (15 deterministic runs)`, `timed_reset: PASS (15 deterministic runs)` |
| Firmware build | `make -C firmware/hybrid_slice clean all` | pass, `fw.bin` hash in release manifest |
| Release documentation | verification reports, release manifest, unsupported features and traceability updated | present |

Standalone binaries: `test_common`, `test_secure`, `test_isp`, `test_ldc`,
`test_sip`, `test_platform`, `test_manifest_drift`, `test_memory`,
`test_fabric`, `test_smmu`, `test_dram`, `test_camera_pipeline`,
`test_system_control`, `test_npu`, `test_display`, `test_sail`, `test_scp`,
`test_hsio`, `test_peripheral` — all print `PASSED` and exit 0.

## Scenarios A–G

| Scenario | Evidence | Result |
|---|---|---|
| A. Application boot / MMIO / IRQ | Real AArch64 guest firmware boots 2 APP vCPUs, drops EL3→NS EL1, reads HSM version through legacy proxy, configures SMMU/IP registers, receives GICv3 legacy dev500 ISP completion IRQ, verifies output; QEMU `machine-init`, `cpu-probe`, `memory-map`, `gic-topology` tests | PASS |
| B. Camera to display | `tests/video/test_camera_pipeline.cpp`: camera sensor→I2C→deserializer→CSI-RX→ISP pass-through→LDC identity→DPU two-plane composition golden at XRGB8888 output; plus `tests/display` GPU/DPU/Codec/DSC/eDP/SLC tests | PASS (hardware-local pipeline) |
| C. Secure boot | `test_secure` crypto KAT/negative tests + QEMU `hsm`, `secure-boot`, `secure-boot-revoked-lifecycle`, `secure-systemc-full/boot-negative`, `otp`, `reset-domains-secure` qtests | PASS |
| D. DMA fabric / memory | `test_fabric`: 9-stage order, command→access_type derivation, per-request burst admission, standalone `ArbitrationPolicy` equal/weighted unit test (not integrated multi-master contention), partial error, timing formula; `test_dram` config power-of-two validation + row hit/miss/conflict; `test_smmu`/`test_camera`/`test_npu`/`test_hsio` fabric paths; `test_system_control` System DMAC + `test_sail` SafetyDmac + `test_peripheral` IO-DMAC | PASS |
| E. Safety fault | `tests/safety/test_sail.cpp`: DCLS Level 1 comparator match/mismatch/first-fault/injection/reaction matrix, Safety Monitor policy/log/IRQ/ack/domain events; DCLS Level 2 explicit `UNSUPPORTED` | PASS (Level 1; Level 2 gated) |
| F. SCP power sequence | `tests/system/test_scp.cpp`: Phase 7 PowerController ON→TRANSITION→OFF blocks transactions (`POWER_OFF`), retention SRAM configured, deterministic wake/boot, PLL fault recovery, PVT→Safety Monitor, MHU round-trip/reset isolation | PASS |
| G. Phase 5.5 bootable slice | `tests/e2e/test_hybrid_slice.py --repeat 15` functional + timed/reset runs; guest markers `SLICE_RESULT PASS` including non-identity SMMU translation, stale-TLB invalidation, fault/no-side-effect, guest IRQ, async timed progress, reset cancellation | PASS (both profiles, 15 deterministic runs) |

## Architecture / ownership / integration verification

- Ownership and boundary verified in `docs/architecture/ownership-matrix.md`, `qemu-systemc-boundary.md` and
  `docs/architecture/dma-routing-ownership.md`: QEMU owns CPU execution (A720AE/R52/M85 TCG), native devices, GIC/NVIC
  and legacy windows; SystemC owns legacy dev1–6 proxies, SystemC SMMU guest MMIO
  (dev100, QWP-1), shared fabric/SMMU/MemoryService/DRAM front-end, and reduced
  Phase 6–10 models (hardware-local/test-only, no duplicate aperture/state).
- Single-owner DMA/SMMU: QWP-4 qtest denies all QEMU DMA-fabric masters and proves
  SystemC DMA reaches QEMU guest RAM with zero QEMU fabric faults; guest firmware
  uses SystemC fabric → SystemC SMMU → MemoryService/DRAM → QemuRamBackend master 0
  direct route after touching the SystemC SMMU block. No double translation.
- Memory accessibility: `configs/soc_address_map.json` sole numeric authority;
  `test_manifest_drift` checks generated header/hash; QEMU CPU direct RAM/fetch
  remains `qemu_direct` (bypass documented); 4 GiB RemoteMemory/backend limit
  enforced by `QemuRamBackend` (Option B segment partial completion tested).
- Address-map drift: all new Phase 6–10 apertures are `owner=systemc`,
  `cpu_access=none`, `backend=hardware_local` test-only regions; no QEMU constant
  conflicts; QEMU owner windows unchanged.
- Time-sync: Phase 0 non-blocking Remote-Port socket fix remains; Phase 5.5 async
  timed guest test proves timed worker progress/causality/repeatability; QEMU
  virtual clock and SystemC `sc_time` remain independent domains; no global
  synchronized CPU/SystemC time claim and no host wall-clock modeled time.
- Cache visibility: Phase 5.5 default `simulation` mode; guest CPU writes source,
  SystemC DMA reads/writes, guest CPU verifies; cache-maintenance ops modeled =
  none (skipped/assumed simulation semantics); report explicitly states no
  hardware cache coherency proof.
- Control endpoint: QWP-3 not implemented; `ControlClient` actions return explicit
  `UNSUPPORTED` (Phase 1 tests); legacy dev90 reset remains working.
- IRQ: legacy dev500 8-wire mapping preserved and used by guest IRQ mode; QWP-2
  new wire expansion not implemented and not claimed; new IP models retain local
  status/W1C registers (hardware-local tests).
- Single-owner audit: Phase 7 infrastructure owns clock/reset/power/PLL/MHU/IRQ
  router/timestamp/system DMAC; Phases 8–10 reuse these services (DSC/eDP/DPU use
  Phase 7 semantics where integrated, HSIO PTP/IO-DMAC use Phase 7 timestamp/fabric
  wrappers); no duplicate implementation in later phase models.
- Capabilities/limitations: R52/M85 TCG caveats, no PACBTI/caches, TCM layout gap,
  no vendor DCLS lockstep, reduced models and unsupported features are recorded in
  `docs/architecture/limitations.md` and `docs/verification/unsupported-features.md`.
- No fake-success stubs: all unsupported/NYI paths return explicit errors (DCLS
  Level 2, UFS extended abort, DPU unsupported formats, camera unsupported
  formats, NPU unsupported ops, QEMU QWP-2/3/5, optional backends).
- Address map manifest version/hash and exact QEMU/SystemC/compiler versions are
  recorded in `release-manifest.md`; test commands/results are captured here,
  `docs/verification/phase5.5-report.md` and `docs/verification/traceability.md`.

## Opus review fixes (2027-01-01)

| Finding | Fix | Evidence |
|---|---|---|
| P1.1 SMMU L0 walker range | Full 8 KiB L0 table must fit in walker window; L0 descriptor address checked before read | `test_smmu` 4 KiB/0x5000 rejection + no out-of-window walker reads |
| P1.2 integrated WRR/queue claim | Documented synchronous per-request fabric, per-request admission bounds, standalone WRR primitive, `per_master_outstanding` unenforced, `queue_wait_ns=0`; removed multi-master contention claim | `dma-fabric-contract.md`, `dma-routing-ownership.md`, `limitations.md`, code comments |
| P1.3 DMA command/access mismatch | `submit()` derives effective `access_type` from `command` for firewall/SMMU/post-policy/target | `test_fabric` derivation/deny tests; `test_smmu` read-only leaf write-denied test |
| P1.4 unknown Remote-Port master fail-open | Only `master_id=0` direct route; unknown IDs require registered `master_as`, otherwise generic bus error with no memory/MMIO access | QEMU qtest `rport-unknown-master-id` (RAM and UART0 MMIO unchanged) |
| P2.1 snapshot overwrite race | Snapshots captured once only when fault latched and preserved until release; pre-fault reads do not lock empty snapshot | `test_smmu` pre-fault, repeated-read, requester A(ID1)/B(ID2) interleaved W1C, release tests |
| P2.2 address-map release check | `check_qemu()` checks manifest release QEMU commit, `QEMU_RELEASE_COMMIT`, constants and generated QEMU map header; skipped check no longer claims full success | `tools/socmap_gen.py`, `make check-manifests-release`, `test_socmap_gen.py` |
| P2.3 DRAM configuration/mapping | Reduced mapping accepts only `controller_count=1`, `channels`/`banks_per_channel` in `{1,2,4}`; reject 0/multi-controller/non-power-of-two/values >=8; verify 4x4 bank/channel/row independence | `test_dram` invalid/valid config and 4x4 independence tests; docs limits updated |
| P2.4 e2e stress reproducibility | Harness `--repeat N` runs each scenario N times with deterministic comparison and manifest `runs` | `python3 tests/e2e/test_hybrid_slice.py --repeat 15` PASS |
| P3 stale Remote-Port comments / internal docs | Updated QEMU capability/layout comments; removed internal plan/requirements docs and links from release tree | QEMU commit `ee0720727c`; docs tree cleanup |

## Known limitations / risks (summary)

- All Phase 6–10 IP models are reduced functional/behavioral test-only models, not
  QEMU-visible and not silicon/cycle accurate; QEMU owner windows were not migrated.
- `DmaFabric::submit()` is synchronous per request; concurrent multi-master target queues/WRR contention and
  `per_master_outstanding` are not modeled (standalone `ArbitrationPolicy` only).
- Reset-domain CPU resets are queued to vCPU work queues while GIC/peripheral resets execute in the sysctrl
  MMIO handler; simultaneous multi-vCPU traffic during reset is not modeled/tested.
- DCLS Level 2 real-CPU observation is gated/unsupported; TCM 64+64 KiB layout
  remains a QEMU-side gap.
- QWP-2 (generic IRQ wires), QWP-3 (CPU execution-state control), QWP-5 (CPU
  SystemC memory proxy) are not implemented; no claim of new guest IRQ wires or
  CPU reset/power control.
- Reduced DRAM address mapping supports one controller with `channels`/`banks_per_channel` in `{1,2,4}`
  (fixed bank `[13:12]`, channel `[15:14]`, row `[31:16]`); multi-controller, wider fields and concurrent
  bank-queue backpressure are not modeled.
- Full ARM SMMUv3 compliance (reduced MMU-L1 requires the full 8 KiB L0 table inside the walker window),
  hardware cache coherency, analog/proprietary PCIe/UFS/Ethernet/CAN/DPU/codec/DSC/eDP/NPU/GPU fidelity,
  and Linux/RTOS driver completeness are out of scope and explicitly disclosed.
