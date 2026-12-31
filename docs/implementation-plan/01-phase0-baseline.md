# Phase 0 — Baseline and compatibility capture

Status: implemented (2026-12-31; baseline docs/vectors captured; see `07-hybrid-soc-overview.md` for the
successor hybrid-SoC feasibility baseline and QEMU rebuild caveat)
Depends on: clean `autovsoc-cosim` @ `6c9adb3`; QEMU WSL `/home/duoq/autovsoc-src` @ `2187f4bf45`.

## Goal

Record the exact current behaviour and build/test baseline before touching any code, create the documentation skeleton,
and capture golden outputs that later phases must match byte-for-byte.

## Tasks

### 1. Documentation skeleton (`docs/` in `autovsoc-cosim`)

Create `docs/` structure per spec §12.1:

- `docs/architecture/current-state.md`
  - Component inventory with file paths: `IspModule`/`LdcModule` (inline headers, synchronous `run()` from `write_reg(0x24)`/`write_reg(0x30)`), `HsmModule` (synchronous `run_command()` from `write_reg(0x10)`), `KeyVault` (16 slots, 64 B, `memset` zeroize), `ShaEngine`/`AesEngine`/`EcdsaEngine`/`CryptoEngine`, `TrngModule`, `SecdebugModule`, `BootctrlModule` (uses `HsmModule::hmac_boot`), `RemoteOtp`, `RemoteMemory`/`MasterSecureMemory`, `RegTlmBridge`, `CtrlBridge`, `AutoVSocCosimTop`.
  - Device IDs/windows/IRQ wires table (verified: dev 1..6, 20, 90, 500; wires 0..7; bases `0x2400_0000`, `0x2420_0000`, `0x2430_0000`, `0x1000_8000`, `0x2210_0000`, `0x2220_0000`; size `0x1000`).
  - Master ID routing: `sysmem` master 0 → QEMU `address_space_memory`; `isp_mem`/`ldc_mem` master 2/3 → `autovsoc_rport_set_master_as()` → DMA-fabric master AddressSpace → SMMUv3 platform master with fixed StreamID = fabric master id (PL080=0, CSI=1, ISP=2, LDC=3, DPU=4). Document that `master_id` is not a generic StreamID field.
  - Reset path: QEMU `autovsoc_rport_ctrl()` on `RP_DEV_CTRL` (90) → `CtrlBridge` → `reset_module(id)` → `reset()` + `update_irqs()`.
  - Transport boundary: legacy Remote-Port v4.x busaccess layout; no extended caps/byte-enable/ATS; QEMU-side windows are generic `autovsoc-rport-proxy`.
  - Baseline build/test commands (WSL):
    ```bash
    make -C /mnt/d/Auto-vSoC-Lab/autovsoc-cosim BUILD=/home/duoq/autovsoc-cosim-repo-build -j4
    make -C /mnt/d/Auto-vSoC-Lab/autovsoc-cosim BUILD=/home/duoq/autovsoc-cosim-repo-build test
    ```
  - Baseline qtest commands:
    ```bash
    export QTEST_QEMU_BINARY=/home/duoq/autovsoc-build/qemu-system-aarch64
    export AUTOVSOC_SC_BIN=/home/duoq/autovsoc-cosim-repo-build/autovsoc-cosim
    /home/duoq/autovsoc-build/tests/qtest/autovsoc-v1-test -l   # test paths use /aarch64/autovsoc-v1/...
    ```
  - List of characteristics to refactor (spec §1.4): synchronous jobs, inline ISP/LDC, unvalidated `RegTlmBridge`, `RemoteMemory` without range/null checks, no timing/DMA abstraction, standalone-only tests.
  - **Post-Phase-0 hardening note (2026-12-31):** these baseline gaps were partly closed before Phase 1: `RegTlmBridge`/`CtrlBridge`/`RemoteMemory` validation, Key Vault `OPENSSL_cleanse` + RAII temp-buffer cleanse, AES-CTR 64-bit source/IV/dest validation, AES-CMAC zero-length skip-read, `OtpTarget`/`RemoteOtp` failure propagation → `BAD_ARG`, BootCtrl digest clear at START. Tests added in `tests/test_secure.cpp`; see `docs/architecture/current-state.md` and `plans/00-overview.md`. ISP/LDC/HSM execution remains synchronous/inline as recorded above.

- `docs/register-maps/hsm.md`, `isp.md`, `ldc.md`, `trng.md`, `secdebug.md`, `bootctrl.md`, `remote-port.md`
  - From current source headers/README and QEMU `tests/qtest/autovsoc-v1-test.c` as evidence.
  - Per register: offset, name, reset value, access policy, side effects, bit fields. Per device: commands, result codes, capability bits, IRQ bit mapping, reserved offsets.
  - HSM: offsets `0x00` version `0x00010000`, `0x04` capability, `0x08` control, `0x0c` status, `0x10` command, `0x14` src, `0x18` dest, `0x1c` length, `0x20` key slot, `0x24` algorithm, `0x28` result, `0x2c` irq status, `0x30` irq enable, `0x34` irq clear (read 0, W1C bits 0..2; clearing bit 2 also clears `security_event` bit 0), `0x38` security event. Commands 1..7, results 0..6, caps bits 0..5.
  - ISP/LDC: offsets as in `include/isp_module.h` / `include/ldc_module.h` (ISP `0x00..0x34`, LDC `0x00..0x40`), format/mode encodings, `kMaxDim = 256`, Q16.16 radial coefficients.

- `docs/verification/baseline-report.md`: actual commands run, build output summary, `make test` result (pass/fail counts), qtest baseline result per SystemC test (passed/skipped), noting that functional profile is immediate and wall-clock is never used for simulation assertions.

- `docs/verification/requirements-to-tests.md`: skeleton table (spec section/feature → source module → test → doc), filled per phase.

### 2. Golden data capture

Using the current (pre-refactor) `IspModule` / `LdcModule` with `SimpleMemory`, generate golden outputs and store under
`tests/vectors/` (binary or hex text + small README documenting inputs and layouts):

- ISP RGB888 pass-through with stride padding (e.g. 4×2, stride 12).
- ISP RGB888→ARGB8888 with stride padding, distinct channels, odd dimensions (e.g. 5×3, src_stride 15, dest_stride 20).
- LDC identity 8×8, src/dest stride 24 (matches QEMU qtest pattern).
- LDC radial `k1 = -8192` (Q16.16 -0.125), `k2 = 0`, 8×8.
- ISP/LDC edge cases for first/last pixel and padding bytes (dest padding expected zero).

Vectors are the contract for Phase 2/3 golden tests and must be regenerated only if a deliberate, tested compatibility change is approved.

### 3. Baseline execution

- Build current tree in WSL; run `make test` (`build/test_secure`) and record output.
- Run QEMU SystemC qtests with fresh binary (`AUTOVSOC_SC_BIN`) and record which pass/skip; record the exact test paths (`/aarch64/autovsoc-v1/secure-systemc-smoke`, `.../video-systemc`, etc.).
- Provenance: the baseline report must record exact cosim/QEMU revisions, SystemC version, binary paths/checksums, commands run, whether results were reproduced in the current worktree, and that new docs/vectors are untracked relative to `6c9adb3`; do not claim Phase 0 gate met until artifacts are tracked/reproducible.
- No code changes in this phase.

## Deliverables

- `docs/architecture/current-state.md`
- `docs/register-maps/*.md`
- `docs/verification/baseline-report.md`
- `docs/verification/requirements-to-tests.md` (skeleton)
- `tests/vectors/` golden files + README

## Gate

Baseline build and tests executed and results recorded; docs and golden vectors committed to working tree; no behaviour changed.
