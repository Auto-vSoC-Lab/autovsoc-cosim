# Final engineering report (spec §18.5)

Status: implemented and verified (2026-12-31)
Repository: `Auto-vSoC-Lab/autovsoc-cosim` (baseline `6c9adb3` + working tree changes)
QEMU: `/home/duoq/autovsoc-src` @ `2187f4bf45`, build `/home/duoq/autovsoc-build`

## 1. Final architecture

See `../architecture/overview.md` for the full layer diagram. Summary:

- Adapter: `src/bridge_tlm.h` (`RegTlmBridge`, `CtrlBridge`, `RemoteMemory`,
  `MasterSecureMemory`, `RemoteOtp`).
- Infrastructure: `SocConfig`, `DeviceMap`, `ResetController`, `ClockDomainConfig`,
  `TraceSink`, `DmaMasterRegistry`.
- IP subsystems: ISP (`ips/isp`), LDC (`ips/ldc`), SIP (`ips/sip`, external class
  `HsmModule`). Each owns a register bank, job/command scheduler, DMA channel, timing
  model, IRQ controller and event-driven `on_irq_change` callback.
- Separate unchanged devices: TRNG, SecDebug, BootCtrl (+ `RemoteOtp`).
- Functional backends: OpenSSL via `CryptoEngine` and SIP engine wrappers.

## 2. Current-to-target component mapping

| Baseline | Final |
|---|---|
| Inline `IspModule` / `LdcModule` headers | `include/ips/{isp,ldc}/*`, `src/ips/{isp,ldc}/*`; compatibility wrapper headers |
| `src/hsm_module.cpp`, `src/key_vault.cpp`, `include/hsm_module.h` | `include/src/ips/sip/*` (registers, scheduler, Key Vault, engines, `sip_ip`); wrapper `hsm_module.h` and `key_vault.h` |
| Monolithic `bridge_tlm.h` | Hardened adapter: payload/command/range validation, explicit little-endian, optional register-access delay, OTP failure propagation |
| `cosim_top.cpp` literals | Composition using `SocConfig`, `DeviceMap`, `ResetController`, `DmaMasterRegistry`, `TraceSink`, `on_irq_change` callbacks |
| No common helpers | `include/common/*`, `include/infrastructure/*`, `src/common/*`, `src/infrastructure/*` |
| `test_secure` only | `test_common`, `test_isp`, `test_ldc`, `test_sip`, `test_secure` |

## 3. Added / modified / deleted files

**Added:**

- `include/common/`: `dma_channel.h`, `dma_master_registry.h`, `ip_state.h`,
  `ip_timing.h`, `irq_controller.h`, `register_access.h`, `trace.h`,
  `secure_mem.h`
- `include/infrastructure/`: `clock_domains.h`, `device_map.h`,
  `reset_controller.h`, `soc_config.h`
- `include/devices/`: `trng_module.h`, `secdebug_module.h`, `bootctrl_module.h`
- `include/ips/isp/`: `isp_ip.h`, `isp_pipeline.h`, `isp_registers.h`, `isp_stage.h`
- `include/ips/ldc/`: `ldc_ip.h`, `ldc_registers.h`, `ldc_coordinate.h`,
  `ldc_interpolation.h`
- `include/ips/sip/`: `sip_ip.h`, `sip_registers.h`, `sip_scheduler.h`,
  `key_vault.h`, `engines/{sha,aes,hmac,ecdsa}_hardware_engine.h`,
  `engines/{crypto,sha,aes,ecdsa}_engine.h`, `engines/engine_result.h`
- `include/legacy/`: thin compatibility wrappers for moved header names
- `src/common/trace.cpp`, `src/infrastructure/{soc_config,reset_controller}.cpp`,
  `src/devices/bootctrl_module.cpp`
- `src/ips/isp/{isp_ip,isp_pipeline,isp_registers}.cpp`
- `src/ips/ldc/{ldc_ip,ldc_registers}.cpp`
- `src/ips/sip/{sip_ip,sip_registers,sip_scheduler,key_vault}.cpp`,
  `src/ips/sip/engines/{crypto_engine,sha_hardware_engine,aes_hardware_engine,
  hmac_hardware_engine,ecdsa_hardware_engine}.cpp`
- `tests/common/test_common.cpp`, `tests/isp/test_isp.cpp`,
  `tests/ldc/test_ldc.cpp`, `tests/sip/test_sip.cpp`
- `docs/architecture/{overview,transport-and-dma,limitations}.md`,
  `docs/verification/final-report.md` (plus earlier Phase 0 docs/vector data)

**Modified:** `Makefile`, `README.md`, `include/bootctrl_module.h`,
`include/hsm_module.h`, `include/isp_module.h`, `include/ldc_module.h`,
`include/key_vault.h`, `src/bootctrl_module.cpp`, `src/bridge_tlm.h`,
`src/cosim_top.cpp`, `tests/test_secure.cpp`, `docs/**`.

**Deleted:** `src/hsm_module.cpp`, `src/key_vault.cpp` (moved into `src/ips/sip/`).

## 4. Register compatibility report

Unchanged and verified by tests:

- Device IDs: HSM 1, TRNG 2, SecDebug 3, BootCtrl 4, ISP 5, LDC 6, MEM 20, CTRL 90,
  WIRES 500.
- MMIO bases/sizes: `0x2400_0000`, `0x2420_0000`, `0x2430_0000`, `0x1000_8000`,
  `0x2210_0000`, `0x2220_0000`, all `0x1000`.
- HSM offsets `0x00..0x38`, commands 1..7, results 0..6, capability bits 0..5;
  ISP offsets `0x00..0x34`; LDC offsets `0x00..0x40`; TRNG/SecDebug/BootCtrl maps.
- IRQ wires 0..7 in the original order; `QEMU` ABI tests and qtest suite pass.

## 5. Remote-Port / DMA routing

`sysmem` master 0 (HSM/BootCtrl/OTP/general), `isp_mem` master 2, `ldc_mem` master 3
via `MasterSecureMemory`. `master_id` is a QEMU routing key, not a generic SMMU
StreamID. Details in `../architecture/transport-and-dma.md`.

## 6. Build commands and output summary

```bash
make -C /mnt/d/Auto-vSoC-Lab/autovsoc-cosim \
     BUILD=/home/duoq/autovsoc-cosim-repo-build -j4
make -C /mnt/d/Auto-vSoC-Lab/autovsoc-cosim \
     BUILD=/home/duoq/autovsoc-cosim-repo-build test
```

Clean rebuild exit 0; `build/autovsoc-cosim` produced. No first-party warnings
(with `-Wall -Wextra`); third-party libremote-port unused-parameter warnings come from
vendored headers/objects. Warning provenance: all warnings are in
`third_party/libsystemctlm-soc/...`.

## 7. Tests executed and results

Standalone (`make test`):

- `build/test_common` — `ALL COMMON TESTS PASSED`
- `build/test_secure` — `ALL SECURE SYSTEMC TESTS PASSED`
- `build/test_isp` — `ALL ISP TESTS PASSED`
- `build/test_ldc` — `ALL LDC TESTS PASSED`
- `build/test_sip` — `ALL SIP TESTS PASSED`

QEMU qtests (fresh `AUTOVSOC_SC_BIN`, `QTEST_QEMU_BINARY=/home/duoq/autovsoc-build/qemu-system-aarch64`):

```bash
/home/duoq/autovsoc-build/tests/qtest/autovsoc-v1-test
```

Result: **37/37 tests ok** (machine-init, memory-map, cpu-probe, uart-mmio, uart-console,
gic-topology, mailbox, reset-domains, power-sequence, dma, can, eth, i2c-spi-gpio-timer-wdt,
otp, trng, secdebug, hsm, secure-boot, secure-boot-revoked-lifecycle, alert-fanout,
reset-domains-secure, csi, isp, ldc, dpu, video-pipeline, system-integration, m85-irq,
smmu-pcie, platform-smmu, dma-fabric, secure-systemc-smoke, secure-systemc-full,
secure-systemc-boot-negative, video-systemc, video-systemc-pipeline, all-systemc).

Functional immediate read-after-write compatibility is exercised by the SystemC qtests
(e.g. `secure-systemc-*`, `video-systemc*`) and standalone tests.

## 8. Timing model and example result

- `TimingParams`: `setup_ns`, `dma_fixed_ns`, `dma_bytes_per_sec`,
  `process_work_units_per_sec`, `completion_ns`, `reg_access_ns`.
- Functional profile (default): all modeled delays zero; START/COMMAND completes before
  the write returns (output, status/result, IRQ visible to next MMIO read).
- Timed profile (`AUTOVSOC_PROFILE=timed`, simulation estimates/TBD):
  `T_job = T_setup + T_dma_read + T_processing + T_dma_write + T_completion`.
- Example measured in `tests/isp/test_isp.cpp`: 4x2 RGB888 pass-through with
  `setup=100 ns`, `dma_fixed=10 ns` per row read+write, `completion=50 ns` →
  completion at `100 + 2*(10+0+10) + 50 = 190 ns` simulation time (verified equal to
  `last_job_time()` and IRQ assertion time; output visible before IRQ).
- LDC 4x4 timed test: `170 ns`; SIP SHA-256 3-byte timed test: `170 ns`.

## 8a. Post-review hardening (2026-12-31)

- Timed profile output commit ordering fixed: ISP/LDC/SIP compute locally, wait modeled
  read/processing/DMA-write latency with generation checks, then commit output to guest
  memory and wait completion before publishing DONE/result/IRQ. Reset during a modeled
  wait cancels before pending output commit (tests added for ISP/LDC/SIP at processing,
  DMA-write and completion phases; destination sentinel checks).
- Resource limits hardened: 64-bit row/frame/pixel products, ISP frame-byte and total-pixel
  caps, strict env parsing (negative/trailing rejected), hard maxima in `SocConfig`,
  `AUTOVSOC_TRACE` boolean parsing, `dma_chunk` injected into all IPs.
- `DmaChannel` timing ownership clarified (IP owns timing; no double count).
- Tests added for register descriptor metadata vs runtime behavior and env config
  validation in `test_common`; `DeviceMapEntry.rp_dev` duplicate field removed.
- SIP timed stage ordering aligned with ISP/LDC: SETUP → DMA read latency → DMA read
  → processing → processing latency → DMA write latency → commit/Key Vault update →
  completion, with generation checks after every wait and source-mutation/reset-phase
  tests; `LOAD_KEY` commits to the vault only after its modeled read/processing/write
  phases.
- `DmaChannel` range validation uses subtraction-based 32-bit boundary checks; tests
  cover address 2^32, `UINT64_MAX`/`SIZE_MAX` lengths and exact boundaries.
- Added `SecureBuffer` RAII cleanse utility (`include/common/secure_buffer.h`) used for
  SIP key/IV/plaintext buffers; zeroization tests in `test_common`.
- Register metadata represents SIP `COMMAND` as `WO_R` (write-only trigger with readback);
  Makefile includes dependency files for all five test binaries; legacy include-path
  migration documented in README and architecture overview.

## 8b. Follow-up hardening verification

Tested commit: `3ff0e231486dd964e7a1be73d372b0b0d0149aaa`
(branch `feature/ip-centric-ip-subsystems`, tree clean after commit)

Commands and results (WSL, `/mnt/d/Auto-vSoC-Lab/autovsoc-cosim`):

- `make BUILD=/home/duoq/autovsoc-cosim-repo-build clean` — exit 0 (build dir removed).
- `make BUILD=/home/duoq/autovsoc-cosim-repo-build -j4` — exit 0, binary produced.
  Compiler warnings: 162 total, all in vendored `third_party/libsystemctlm-soc/...`
  (unused-parameter warnings); zero warnings in first-party `src/`, `include/`, `tests/`.
- `make BUILD=/home/duoq/autovsoc-cosim-repo-build test` — exit 0:
  `test_common`, `test_secure`, `test_isp`, `test_ldc`, `test_sip` all PASS.
- QEMU qtests:
  `QTEST_QEMU_BINARY=/home/duoq/autovsoc-build/qemu-system-aarch64 AUTOVSOC_SC_BIN=/home/duoq/autovsoc-cosim-repo-build/autovsoc-cosim /home/duoq/autovsoc-build/tests/qtest/autovsoc-v1-test`
  — 37/37 `ok`.
- Incremental dependency test: after `touch include/common/ip_state.h
  include/ips/sip/sip_registers.h`, `make ... -j4` rebuilt the dependent app objects
  (`cosim_top.o`, `isp_ip.o`, `ldc_ip.o`, `sip_ip.o`, `bootctrl_module.o`,
  `sip_registers.o`, `sip_scheduler.o`); `make ... test` rebuilt all five test objects and
  all tests passed.

New coverage added for this pass:

- `test_sip`: `test_timed_commit_and_reset` (reset during read latency, processing latency,
  DMA-write latency, completion; LOAD_KEY pending vault update) and
  `test_dma_read_mutation_timing` (source buffer mutated during modeled read latency for
  SHA-256 and LOAD_KEY).
- `test_common`: subtraction-based `DmaChannel::range_ok` boundaries (`2^32`, `2^32-1`,
  `UINT64_MAX`, `SIZE_MAX`), `SecureBuffer` cleanse/resize/move checks, `COMMAND` `WO_R`
  register metadata check.

## 8c. Second review fixes

- ECDSA verify failure (`VERIFY`) now executes the same modeled processing latency as a valid verify; execution
  state (`processing_executed`) is tracked separately from crypto result, and only successful commands commit
  output.
- Zero-byte DMA transfers incur no fixed overhead (`dma_delay(0) == 0`); commands without output DMA
  (ECDSA, LOAD_KEY) incur no DMA-write latency; LOAD_KEY uses separate `TimingParams::key_vault_write_ns`.
- `SecureBuffer` cleanses only the `[0, size())` element range, cleanses moved-from sources, includes `<utility>`,
  and exposes a cleanse observer used by a lifetime-safe zeroization test (no dereference after clear).
- Removed unused `DmaError::ZeroLength`; zero-length DMA is an explicit no-op `Ok` contract.
- Added timed tests: ECDSA valid/invalid same processing latency, zero-length CMAC, and LOAD_KEY latency
  (verifying no DMA-write fixed overhead and `key_vault_write_ns` modeling).

## 9. Known limitations / TBDs

See `../architecture/limitations.md` (no cycle accuracy, legacy Remote-Port boundary,
RemoteMemory per-chunk delay discarded, software Key Vault, OpenSSL backend, OTP owned by
QEMU, model resource limits, one in-flight SIP command, timing values are estimates).

## 10. Recommended next milestone

- Add a QEMU qtest with a polling loop under `AUTOVSOC_PROFILE=timed` to exercise
  delayed completion end-to-end (QEMU-side change; SystemC timed behavior is already
  covered by standalone tests).
- Consider a tiled/cache LDC path and hardware-model crypto cores only if moving toward
  RTL; use `../ip-specs/rtl-readiness.md` as the gap checklist.
