# Current state — Auto-vSoC v1 SystemC TLM backend (baseline)

Date: 2026-12-31
Repository: `Auto-vSoC-Lab/autovsoc-cosim` @ `6c9adb3` (clean working tree at Phase 0 start)
QEMU counterpart: `Auto-vSoC-Lab/qemu` @ `2187f4bf45` (`origin/master`, WSL `/home/duoq/autovsoc-src`)
Specification: `Auto-vSoC_Hardware-IP_SystemC_Architecture_Spec_v0.1.md`

This document is the Phase 0 compatibility inventory. The source code is the ground truth; QEMU
`tests/qtest/autovsoc-v1-test.c` provides the end-to-end evidence of the QEMU-visible contract.

## 1. Repository inventory

| File | Lines | Role |
|---|---:|---|
| `include/hsm_module.h`, `src/hsm_module.cpp` | 70 / 258 | HSM/SIP register model + synchronous command execution |
| `include/key_vault.h`, `src/key_vault.cpp` | 26 / 47 | 16-slot, 64-byte Key Vault (`OPENSSL_cleanse` zeroize) |
| `include/sha_engine.h` | 28 | SHA-256 backend wrapper (`sc_module`) |
| `include/aes_engine.h` | 37 | AES-CTR / AES-CMAC backend wrapper |
| `include/ecdsa_engine.h` | 30 | ECDSA P-256 verify backend wrapper (`supported()` unconditional in current build) |
| `include/crypto_engine.h`, `src/crypto_engine.cpp` | 25 / 166 | OpenSSL EVP helpers (SHA-256, HMAC, AES-CTR, AES-CMAC, ECDSA P-256, RNG) |
| `include/engine_result.h` | 11 | `EngineResult { ok, latency }` |
| `include/isp_module.h` | 151 | Inline ISP model (pass-through / RGB888→ARGB8888), synchronous `run()` from register write |
| `include/ldc_module.h` | 191 | Inline LDC model (identity / radial bilinear), synchronous `run()` from register write |
| `include/trng_module.h` | 64 | TRNG with deterministic seeded test mode |
| `include/secdebug_module.h` | 67 | Lifecycle state (OPEN/PROVISIONED/LOCKED/RMA) + debug enable |
| `include/bootctrl_module.h`, `src/bootctrl_module.cpp` | 69 / 129 | Boot control, image hash + HMAC verify via `HsmModule::hmac_boot`, OTP rollback |
| `include/secure_mem.h` | 57 | `SecureMemory` abstraction + `SimpleMemory` test double |
| `src/bridge_tlm.h` | 242 | `RegTlmBridge`, `CtrlBridge`, `RemoteMemory`, `MasterSecureMemory`, `RemoteOtp` |
| `src/cosim_top.cpp` | 174 | `AutoVSocCosimTop` composition + `sc_main` |
| `tests/test_secure.cpp` | 336 | Standalone secure KAT testbench (`make test` → `build/test_secure`) |
| `Makefile` | 65 | Builds `build/autovsoc-cosim` and `build/test_secure` |
| `third_party/libsystemctlm-soc` | — | Pinned Remote-Port submodule |

Total first-party C++ ≈ 2178 lines.

## 2. External interface (QEMU-visible ABI)

### Remote-Port device IDs and MMIO windows (fixed)

| Device | RP device ID | MMIO base | Size | SystemC module |
|---|---:|---:|---:|---|
| HSM / SIP | 1 | `0x2400_0000` | `0x1000` | `HsmModule` |
| TRNG | 2 | `0x2420_0000` | `0x1000` | `TrngModule` |
| SecDebug | 3 | `0x2430_0000` | `0x1000` | `SecdebugModule` |
| BootCtrl | 4 | `0x1000_8000` | `0x1000` | `BootctrlModule` + `RemoteOtp` |
| ISP | 5 | `0x2210_0000` | `0x1000` | `IspModule` |
| LDC | 6 | `0x2220_0000` | `0x1000` | `LdcModule` |
| Guest memory | 20 | — | — | `RemoteMemory` (initiator) |
| Control/reset | 90 | — | — | `CtrlBridge` |
| IRQ wires | 500 | — | — | `remoteport_tlm_wires` (8 lines) |

IDs are defined identically in QEMU `include/hw/misc/autovsoc-rport.h` (`AUTOVSOC_RPORT_DEV_*`,
`AUTOVSOC_RPORT_WIRES_DEV`) and `src/bridge_tlm.h` (`RP_DEV_*`, `RP_WIRES_DEV`).

### IRQ wire indices (fixed)

| Wire | Signal | Source in `update_irqs()` |
|---:|---|---|
| 0 | HSM done | `hsm.irq_done()` = `(irq_status & 1) && (irq_enable & 1)` |
| 1 | HSM error | `hsm.irq_err()` = bit 1 masked |
| 2 | HSM security alert | `hsm.irq_alert()` = bit 2 masked |
| 3 | TRNG | `trng.read_reg(0x08) & 1` (CTRL bit 0) |
| 4 | SecDebug | `secdebug.state() >= 2` (LOCKED/RMA) |
| 5 | BootCtrl | `bootctrl.irq()` (IRQ status bit 0) |
| 6 | ISP | `isp.irq()` = `(irq_status & irq_enable) != 0` |
| 7 | LDC | `ldc.irq()` = `(irq_status & irq_enable) != 0` |

8 wires total (`RP_IRQ_NUM = 8`). QEMU definitions in `include/hw/misc/autovsoc-rport.h`.

## 3. Memory / DMA routing

- `RemoteMemory sysmem` (`master_id = 0`) is the single TLM initiator bound to QEMU's memory device 20
  (`mm_mem`). `xfer()` splits transfers into 4096-byte chunks, sets `genattr_extension::set_master_id()`,
  and fails on any non-`TLM_OK_RESPONSE`.
- `MasterSecureMemory isp_mem(&sysmem, 2)` and `ldc_mem(&sysmem, 3)` tag requests with master IDs 2 and 3.
- HSM, BootCtrl, OTP use `sysmem` (master 0). ISP uses `isp_mem` (master 2); LDC uses `ldc_mem` (master 3).
- QEMU side (`hw/misc/autovsoc-rport.c`): `rp_handle_remote_access()` reads the 16-bit `master_id` at busaccess
  body offset 36 and looks it up in the `master_as` map; unknown IDs fall back to `address_space_memory`.
- QEMU `hw/arm/autovsoc/autovsoc-v1-soc.c` registers only ISP(2) and LDC(3) through
  `autovsoc_rport_set_master_as()` → `autovsoc_dma_fabric_master_as()`. The DMA fabric master AddressSpaces are
  downstream of the SMMUv3 platform masters with fixed StreamID = fabric master ID (PL080=0, CSI=1, ISP=2,
  LDC=3, DPU=4). `master_id` 0 goes directly to `address_space_memory` (bypasses fabric/SMMU).
- `master_id` is therefore a QEMU-machine-specific routing key, not a generic Arm SMMU StreamID field.

## 4. Reset path

- QEMU `autovsoc_rport_ctrl(rport, dev_id)` sends a control request on `RP_DEV_CTRL` (90) for device IDs 1..6.
- SystemC `CtrlBridge::b_transport()` validates write, 4-byte length, address 1..255; calls
  `reset_module(id)`, sweeping `hsm/trng/secdebug/bootctrl/isp/ldc`, then `update_irqs()`.
- `reset()` semantics verified: HSM clears volatile registers/IRQ/security_event and zeroizes Key Vault
  (QEMU qtest expects key slot invalid after SECURE_RESET; SCP reset keeps HSM keys via QEMU reset-domain gating);
  ISP/LDC clear registers/status/IRQ; TRNG resets state/ctrl; SecDebug reset is a no-op (lifecycle persists);
  BootCtrl resets config/result/digest/IRQ (does not touch OTP).

## 5. Transport boundary

- The bundled Remote-Port library includes optional capability/extended-layout support, but the current QEMU peer
  advertises no capabilities in HELLO and negotiates the legacy v4.x busaccess layout; QEMU rejects
  `RP_BUS_ATTR_EXT_BASE`.
- This bridge intentionally does not claim or depend on byte-enable, extended attributes, ATS/PASID,
  cacheability/shareability, or SMMU StreamID propagation; `master_id` 0/2/3 is a QEMU routing key.
- `RegTlmBridge` currently assumes 32-bit, 4-byte aligned register accesses and uses host-endian `memcpy` for the
  4-byte value (relies on a little-endian host; ABI values are little-endian).

## 6. Current behaviour to refactor (spec §1.4)

- ISP and LDC are header-inline classes; `write_reg(0x24/0x30)` calls `run()` synchronously inside the register
  write path.
- HSM `write_reg(0x10)` calls `run_command()` synchronously inside the register write path.
- `RegTlmBridge` hardening (post Phase 0): validates `reg`, `data_ptr`, `data_length == 4`, exact read/write
  command, byte enables, streaming width, alignment and overflow-safe range before dispatch; still uses
  host-endian `memcpy` and no configurable register-access delay.
- `RemoteMemory::xfer()` hardening (post Phase 0): zero length returns true without a transaction; null buffer or
  `addr + len > 2^32` returns false; per-chunk TLM delay is still discarded.
- No common job state/generation model, IRQ helper, DMA channel, timing profile, clock configuration, trace
  or DMA master registry. `update_irqs()` is called from `RegTlmBridge::on_access()` after MMIO accesses and from
  `reset_module()` after CtrlBridge reset; there is no event callback for asynchronous completion.
- `CryptoEngine::ecdsa_supported()` unconditionally returns `true` in this build (OpenSSL EC backend mandatory), so
  ECDSA capability bit 5 is always advertised; README/spec wording about conditional ECDSA was inaccurate for the
  current build.
- No bounded-memory configuration: ISP allocates `dest_stride` bytes (guest-controlled) and LDC allocates
  `src_stride * src_h` / `dest_stride * dest_h` after only simple checks (stride may be huge).
- Key Vault `zeroize()` uses `OPENSSL_cleanse`; temporary key buffers in HSM command paths are cleansed via an RAII
  guard. AES-CTR validates source/IV/destination ranges in 64-bit and AES-CMAC skips the source read at length 0.
- `tests/test_secure.cpp` is a standalone KAT testbench only; no standalone ISP/LDC tests, no async/timing tests.

## 7. Build and baseline status

See `docs/verification/baseline-report.md` for exact commands/outputs. Summary at Phase 0:

- WSL build: `make -C /mnt/d/Auto-vSoC-Lab/autovsoc-cosim BUILD=/home/duoq/autovsoc-cosim-repo-build -j4` — OK.
- `make ... test` → `ALL SECURE SYSTEMC TESTS PASSED`.
- QEMU SystemC qtests (6): `secure-systemc-smoke`, `secure-systemc-full`, `secure-systemc-boot-negative`,
  `video-systemc`, `video-systemc-pipeline`, `all-systemc` — all `ok` with `AUTOVSOC_SC_BIN` pointing at the fresh build.
- Launch form: `./build/autovsoc-cosim <unix-socket-path>` (`sc_main` requires one argument, else exit 2).

## 8. Compatibility constraints for the refactor

- Keep all device IDs, MMIO windows, register offsets/encodings, command IDs, result codes, capability bits,
  IRQ wire indices, DMA master IDs 0/2/3, executable name and launch command.
- Default run must keep synchronous-visible completion (existing qtest reads status/result/IRQ immediately after
  a command write, with no extra arguments or polling loop). Functional profile completion is normative: the
  command write must return only after status/result/output/IRQ are visible to the next MMIO transaction.
- IRQ_STATUS remains latched across new jobs (START/COMMAND does not clear it); W1C and reset are the only clear
  mechanisms. BootCtrl is the exception: its `run()` clears its own IRQ status at start.
- TRNG, SecDebug and BootCtrl remain separate Remote-Port devices; `BootctrlModule` keeps using
  `HsmModule::hmac_boot(slot, msg, len, out)`.
- Unknown hardware parameters (clock rates, timing) stay configurable simulation estimates marked `TBD`.
