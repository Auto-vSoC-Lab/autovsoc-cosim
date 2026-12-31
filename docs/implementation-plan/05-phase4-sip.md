# Phase 4 — SIP asynchronous security subsystem

Status: implemented (2026-12-31; `test_sip` + `test_secure` pass, QEMU secure/SystemC qtests pass)
Depends on: Phase 1 common infrastructure; Phase 2/3 subsystem pattern.

## Goal

Refactor the security block into an asynchronous SIP hardware subsystem with register bank, command scheduler, one
in-flight command, DMA channel, dedicated SHA/AES/HMAC/ECDSA engines, hardened Key Vault and IRQ controller — while
preserving HSM device ID 1, window `0x2400_0000`/`0x1000`, IRQ wires 0/1/2, register map, command IDs, result codes,
capability bits and BootCtrl compatibility.

## Files

```text
include/ips/sip/sip_registers.h
include/ips/sip/sip_scheduler.h
include/ips/sip/engines/sha_hardware_engine.h
include/ips/sip/engines/aes_hardware_engine.h
include/ips/sip/engines/hmac_hardware_engine.h
include/ips/sip/engines/ecdsa_hardware_engine.h
include/ips/sip/key_vault.h
include/ips/sip/sip_ip.h
src/ips/sip/sip_registers.cpp
src/ips/sip/sip_scheduler.cpp
src/ips/sip/key_vault.cpp
src/ips/sip/engines/*.cpp
src/ips/sip/sip_ip.cpp
include/hsm_module.h          # compatibility wrapper including ips/sip/sip_ip.h
include/sha_engine.h, aes_engine.h, ecdsa_engine.h, crypto_engine.h  # compatibility wrappers to moved backends
tests/sip/test_sip.cpp        # build/test_sip
tests/test_secure.cpp         # retained and extended (build/test_secure)
```

Keep `HsmModule` as the canonical public class (spec §12.2) with constructor `HsmModule(sc_module_name, SecureMemory*)`
and existing public methods used by `BootctrlModule` and `cosim_top.cpp`:
`read_reg`, `write_reg`, `reset`, `capability`, `irq_status`, `irq_enable`, `security_event`, `irq_done`, `irq_err`,
`irq_alert`, `hmac_boot(slot, msg, len, out)`.

## Register map (`SipRegisterBank`)

Preserve existing offsets/semantics exactly:

| Offset | Name | Access | Behaviour |
|---:|---|---|---|
| `0x00` | VERSION | RO | `0x00010000` |
| `0x04` | CAPABILITY | RO | bits: 0 SHA256, 1 HMAC, 2 AES128_CTR, 3 AES256_CTR, 4 AES_CMAC, 5 ECDSA_P256 (only if backend supported) |
| `0x08` | CONTROL | RW | write bit 1 sets `security_event` bit 0 and latches IRQ alert bit 2 (existing behaviour) |
| `0x0c` | STATUS | RO | bit 0 busy while a command is executing |
| `0x10` | COMMAND | WO | write triggers command decode/acceptance; value retained readable as `command_` |
| `0x14` | SRC_ADDR | RW | source memory base |
| `0x18` | DEST_ADDR | RW | destination memory base |
| `0x1c` | LENGTH | RW | payload length (operation-specific bounds) |
| `0x20` | KEY_SLOT | RW | Key Vault slot index (0..15) |
| `0x24` | ALGORITHM | RW | stored algorithm selector (existing) |
| `0x28` | RESULT_STATUS | RO | result code 0..6 |
| `0x2c` | IRQ_STATUS | RO | bits: 0 done, 1 error, 2 alert |
| `0x30` | IRQ_ENABLE | RW | bits 0..2 mask |
| `0x34` | IRQ_CLEAR | W1C | bits 0..2; clearing bit 2 also clears `security_event` bit 0; reads 0 |
| `0x38` | SECURITY_EVENT | RO | bit 0 latched security event |
| other | reserved | — | read 0, writes ignored |

- Reset clears control/status/command/addresses/length/slot/algorithm/result/irq/security_event and zeroizes Key Vault (existing reset contract; qtest expects key slot invalid after SECURE_RESET).
- Capability policy: OpenSSL EC backend is mandatory in this build; `CryptoEngine::ecdsa_supported()` returns `true` and ECDSA bit 5 is unconditionally advertised along with SHA256/HMAC/AES128/AES256/CMAC. Document that policy; do not claim conditional ECDSA detection unless real backend detection + capability-off test are implemented.

## Internal components

### `SipCommandScheduler`

- Decodes command ID on `write_reg(0x10, cmd)`.
- If `Busy`: reject without mutating active job context/registers; trace `JobRejectedBusy`; initial implementation supports one in-flight command (no queue).
- If idle: latch immutable `SipJobContext { cmd, src_addr, dest_addr, length, key_slot, algorithm, generation }`; set `command_ = cmd`, `status = busy bit`; transition Accepted → Busy; notify worker event. Starting a COMMAND must NOT clear latched `IRQ_STATUS` — only W1C (`0x34`) or reset clears it; a later error may coexist with an uncleared prior DONE bit.
- Worker completion: publish result (`result_status_`), clear busy status bit, latch IRQ status (`OK ? bit0 : bit1`; alert bit 2 only from control), update `state`, invoke `on_irq_change`.
- Reset: bump generation, clear state/registers, zeroize vault, discard stale completion.

### Engines (reuse existing backends)

- `ShaHardwareEngine`: wraps existing `ShaEngine` / `CryptoEngine::sha256`.
- `AesHardwareEngine`: wraps existing `AesEngine` (AES-CTR encrypt/decrypt, AES-CMAC via `CryptoEngine`).
- `HmacHardwareEngine`: HMAC-SHA256 via `CryptoEngine::hmac_sha256` with key retrieved internally from Key Vault.
- `EcdsaHardwareEngine`: wraps existing `EcdsaEngine` / `CryptoEngine::ecdsa_p256_verify`.
- Backends only compute; SIP owns scheduling, DMA, timing, status, IRQ. No backend call from the raw MMIO write handler; the worker thread invokes them.

### `KeyVault` hardening (`include/ips/sip/key_vault.h`, `src/ips/sip/key_vault.cpp`)

**Status (2026-12-31):** zeroization via `OPENSSL_cleanse`, null checks, and RAII cleansing of temporary key buffers
(`CleanseGuard` in `src/hsm_module.cpp`) are already implemented in the current baseline (`src/key_vault.cpp`,
`src/hsm_module.cpp`). Phase 4 must preserve this behavior when moving the code into `ips/sip/`.

- Preserve `kSlots = 16`, `kMaxKey = 64`, `load/get/valid/length/zeroize`.
- Keep `OPENSSL_cleanse` zeroization and temporary key-buffer cleansing on all exit paths (`CleanseGuard`).
- AES-CTR 64-bit range validation and AES-CMAC zero-length skip-read are also already implemented in `src/hsm_module.cpp`; preserve them in the refactored engines.
- Never expose key bytes through MMIO, logs, trace, exceptions, or guest memory; HMAC/AES/ECDSA never write key material back.
- Document software-model limitations (host memory, no tamper/side-channel resistance).

### `SipDmaEngine`

- Uses common `DmaChannel` around injected `SecureMemory*` (top passes `sysmem` → master 0).
- DMA failure maps to result code `AUTOVSOC_SEC_RES_CRYPTO` (4) as in current code.

### `SipInterruptController`

- Common `IrqController` with done/error/alert bits plus `security_event` latch; `irq_done/irq_err/irq_alert` remain `(status & enable) != 0` per bit; `irq()` level used by top for wires 0/1/2 (preserve split).

### `SipTimingModel`

- Same job timing formula as other IPs; work units per command (e.g. length or 1 for key load; deterministic); functional zero / timed waits.

### `SipModule` / `HsmModule`

- `SC_THREAD(command_worker)` + command event; `write_reg(0x10, cmd)` schedules (no full crypto inside MMIO path). **Functional profile (normative):** the COMMAND write must return only after busy cleared, result/status, output memory writes (for output-bearing commands), and IRQ state are visible to the next MMIO transaction (common job-executor fast path or proven delta-drain). **Timed profile:** command write returns with BUSY (status bit 0) observable; worker completion is event-driven and delayed per command; IRQ after result/status publication.
- Public API preserved; `hmac_boot` stays synchronous (used by `BootctrlModule`), returns false on invalid slot/backend error. Serialization rule: `hmac_boot()` returns false when a SIP command is in flight (Busy) or the module is in Reset; otherwise it reads the Key Vault without interference. Reset cancels the worker via generation check before any vault/engine access and zeroizes the vault; the worker copies key material into a local cleansed buffer before crypto. Document and test this overlap/busy/reset rule.
- Phase 4 wires `on_irq_change` to `AutoVSocCosimTop::update_irqs()` (wires 0/1/2) so timed completion/error/alert/reset updates wires event-driven; Phase 5 only verifies/document.
- AES-CTR/CMAC/ECDSA operation semantics must match current `src/hsm_module.cpp` exactly:

| Command | Validation | Memory / computation | Result on failure |
|---:|---|---|---|
| 1 SHA-256 | `length` 1..4096 (`kMaxBuf`); else BAD_LEN(3) | DMA read src `length`; SHA-256; DMA write 32 bytes dest | CRYPTO(4) on DMA/backend failure |
| 2 HMAC-SHA256 | slot < 16 valid else BAD_SLOT(2); `length` 1..4096 else BAD_LEN(3) | vault key → HMAC-SHA256 over src `length`; write 32 bytes dest | CRYPTO(4) |
| 3/4 AES-CTR enc/dec | slot valid else BAD_SLOT(2); key length 16 or 32 else BAD_LEN(3); `length` 1..4096 else BAD_LEN(3) | range-check src, IV (`src_addr + length + 16`), and dest with 64-bit arithmetic before any DMA; read src `length`; read 16-byte IV at `src_addr + length`; AES-CTR; write `length` bytes dest | CRYPTO(4) on range overflow or DMA/backend failure |
| 5 AES-CMAC | slot valid else BAD_SLOT(2); key length 16 or 32 else BAD_LEN(3); `length` 0..4096 else BAD_LEN(3) (zero-length allowed) | read src `length` (skip read when 0); CMAC; write 16-byte tag dest | CRYPTO(4) |
| 6 ECDSA P-256 verify | backend unsupported → UNSUPP(6); slot valid and key length 64 else BAD_SLOT(2); `length == 96` else BAD_LEN(3) | slot holds 64-byte raw pubkey `X||Y`; src buffer 96 bytes = 32-byte hash + 64-byte signature `r||s`; `dest_addr` unused | invalid signature → VERIFY(5); DMA failure → CRYPTO(4) |
| 7 LOAD_KEY | slot < 16 else BAD_SLOT(2); `length` 1..64 else BAD_LEN(3) | DMA read key; store in vault | CRYPTO(4) on read failure |
| other | — | — | BAD_CMD(1) |

- Command/result/capability encodings are ABI: do not change.
- Alert event: `CONTROL` bit 1 write sets security_event bit 0 and IRQ status bit 2 (existing).

## Tests

### `tests/test_secure.cpp` (retained/adapted, `build/test_secure`)

- All existing KATs preserved: SHA-256("abc"), HMAC-SHA256 RFC 4231 vector, AES-128-CTR encrypt/decrypt, AES-256-CTR if present, AES-CMAC tag, ECDSA P-256 valid/invalid verify (OpenSSL generated vector), LOAD_KEY, bad slot/length cases, BootCtrl secure-boot `hmac_boot` flow, TRNG/SecDebug tests currently in the file.
- Keep test calls working via default functional profile: COMMAND write must complete visibly before return (no extra polling); use the common job-executor fast path, not an unspecified delta scheduling assumption.

### `tests/sip/test_sip.cpp` (`build/test_sip`)

- Commands success/failure:
  - SHA-256 success + bad length (0, 4097) + DMA read/write failure;
  - HMAC success + invalid/unloaded slot;
  - AES-CTR encrypt/decrypt with IV at `src + length`; range-overflow test (source near `UINT32_MAX` wrapping `src + length + 16` → CRYPTO); wrong key length (loaded 20-byte key → BAD_LEN); key lengths 16 and 32; *(range-overflow and zero-length CMAC tests already added to `tests/test_secure.cpp` 2026-12-31)*
  - AES-CMAC known-answer incl. zero-length input semantics;
  - ECDSA valid and invalid signature (result 5), malformed length 96 rule, bad slot;
  - LOAD_KEY invalid slot (16), invalid length (0, 65), read failure;
  - unknown command → BAD_CMD.
- BUSY/rejected command (timed profile): second command while busy ignored/trace; active job's context unchanged; original result correct.
- Reset/zeroization: load key, reset module, slot becomes invalid (HMAC/AES returns BAD_SLOT); volatile state cleared; security_event cleared.
- IRQ done/error/alert: mask, latch, W1C, alert bit clear also clears security_event, level formula, callback; IRQ latch retention across new COMMAND (prior DONE coexists with later ERROR until W1C; reset clears).
- No key material in trace output: enable trace with recognizable key bytes; assert those bytes never appear in captured output; no plaintext dump.
- Timed profile: BUSY bit observable before completion; IRQ asserted after result/status; simulated completion time matches config; callback updates IRQ wires event-driven.
- BootCtrl integration still resolves `HsmModule::hmac_boot`; busy/reset overlap returns false deterministically.
- Capability bit 5 present in current build (OpenSSL EC mandatory); no conditional-off test unless real detection is implemented.
- BootCtrl/RemoteOtp hardening (implemented 2026-12-31): OTP read/burn failure maps to existing `BAD_ARG (5)`; digest cleared at START; `test_secure` covers OTP-read failure and digest clear; Phase 4 keeps these tests and Phase 4/5 runs existing secure-boot/reset-domain qtests.

## Verification / gate

- `build/test_secure` and `build/test_sip` pass.
- QEMU qtest with fresh binary: `/aarch64/autovsoc-v1/secure-systemc-smoke`, `/aarch64/autovsoc-v1/secure-systemc-full`, `/aarch64/autovsoc-v1/secure-systemc-boot-negative`, `/aarch64/autovsoc-v1/hsm`, `/aarch64/autovsoc-v1/alert-fanout`, `/aarch64/autovsoc-v1/reset-domains-secure` pass; immediate read-after-write result/IRQ check verified before gate.
