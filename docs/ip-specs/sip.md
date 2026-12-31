# SIP (Security IP) hardware IP specification

Status: target (Phase 4 planned; baseline captured in `../register-maps/hsm.md`)
Date: 2026-12-31
Implementation files: current `include/hsm_module.h`, `src/hsm_module.cpp`, `include/key_vault.h`, `src/key_vault.cpp`,
engine headers (`sha_engine.h`, `aes_engine.h`, `ecdsa_engine.h`, `crypto_engine.h`); target `include/ips/sip/*`,
`src/ips/sip/*`
QEMU references: `tests/qtest/autovsoc-v1-test.c` (`secure-systemc-*`, `hsm`, `alert-fanout`,
`reset-domains-secure`)
Normative register map: `../register-maps/hsm.md` (external HSM ABI; device ID 1, `0x2400_0000`, IRQ wires 0/1/2)

## 1. Identity and compatibility

- Internal name SIP; external QEMU-visible identity remains HSM device ID 1, window `0x2400_0000`/`0x1000`, IRQ wires
  0 (done), 1 (error), 2 (alert). Canonical public class `HsmModule` (constructor `(sc_module_name, SecureMemory*)`).
- Freeze: registers `0x00..0x38`, commands 1..7, result codes 0..6, capability bits 0..5, `hmac_boot` signature used
  by `BootctrlModule`.
- TRNG, SecDebug, BootCtrl remain separate devices (not merged into SIP).

## 2. Scope and fidelity

- Current baseline: synchronous `run_command()` inside `write_reg(0x10)`, 16-slot/64-byte Key Vault (zeroized with
  `OPENSSL_cleanse`; temporary key buffers cleansed via RAII guard), OpenSSL backends (SHA-256, HMAC-SHA256,
  AES-CTR, AES-CMAC, ECDSA P-256 verify). AES-CTR validates source/IV/destination ranges in 64-bit; AES-CMAC
  zero-length input skips the source read.
- Target: SIP subsystem with register bank, command scheduler (one in-flight), engines, DMA channel, hardened Key
  Vault, timing model, IRQ controller; Functional default immediate completion; Timed opt-in.
- Non-goals: new algorithms/commands, multi-command queue, hardware tamper/side-channel claims.

## 3. External interfaces

- MMIO register target; DMA via `SecureMemory*` (top passes `sysmem` → master 0); IRQ signals done/err/alert →
  wires 0/1/2; `on_irq_change` callback to top; reset via `reset()` (zeroizes Key Vault).
- Clock/timing via `SipTimingParams`/`SocConfig` (estimates/TBD).

## 4. Register and command contract

- Normative ABI: `../register-maps/hsm.md` (VERSION `0x00010000`, CAPABILITY, CONTROL bit 1 alert/security event,
  STATUS busy bit, COMMAND WO with readback, SRC/DEST/LENGTH/KEY_SLOT/ALGORITHM, RESULT_STATUS, IRQ_STATUS/ENABLE/CLEAR
  W1C, SECURITY_EVENT; reserved read 0/write ignore).
- Commands and results per register map (SHA-256 1; HMAC 2; AES-CTR enc/dec 3/4; AES-CMAC 5; ECDSA verify 6; LOAD_KEY 7;
  results OK 0, BAD_CMD 1, BAD_SLOT 2, BAD_LEN 3, CRYPTO 4, VERIFY 5, UNSUPP 6).
- Capability policy: OpenSSL EC backend mandatory in current build; `CryptoEngine::ecdsa_supported()` returns true,
  so bits 0..5 are all advertised. Document unconditional bit 5; do not claim conditional ECDSA detection unless real
  detection + capability-off test are implemented.
- Publication order: output memory writes → RESULT_STATUS + clear busy → latch IRQ_STATUS (OK bit 0, error bit 1) →
  `on_irq_change`. Alert: CONTROL bit 1 sets SECURITY_EVENT bit 0 and IRQ_STATUS bit 2.
- IRQ latch retention: new COMMAND clears/busy-status as defined but MUST NOT clear IRQ_STATUS; W1C (`0x34`) or reset
  only; prior DONE may coexist with later ERROR.

## 5. State machine and sequencing

- **Current baseline:** synchronous; no externally observable BUSY; no busy-reject path.
- **Target:** `SipCommandScheduler` decodes command on `write_reg(0x10)`, latches immutable
  `SipJobContext { cmd, src_addr, dest_addr, length, key_slot, algorithm, generation }`; one in-flight command; while
  BUSY reject/ignore without mutating active context (trace `JobRejectedBusy`); reset bumps generation and discards
  stale completion.
- Functional profile (normative): COMMAND write returns only after busy cleared, result/status, output memory writes
  and IRQ state are visible to the next MMIO transaction (common job-executor fast path or proven delta-drain).
- Timed profile: COMMAND returns with BUSY bit observable; worker completion event-driven after modeled delays.
- `hmac_boot(slot, msg, len, out)` serialization rule: synchronous compatibility path; returns false when a SIP command
  is BUSY or module in Reset; otherwise reads Key Vault without interference. Worker copies key into a local cleansed
  buffer before crypto; generation checked before any vault/engine access after waits.

## 6. Internal architecture and data path

Target components: `SipRegisterBank`; `SipCommandScheduler`; `ShaHardwareEngine`, `AesHardwareEngine`,
`HmacHardwareEngine`, `EcdsaHardwareEngine` (wrap existing OpenSSL backends); `KeyVault`; `SipDmaEngine` (common
`DmaChannel`); `SipInterruptController`; `SipTimingModel`.

## 7. Functional semantics

- Preserve command semantics exactly (see register map table). Key layouts:
  - SHA-256: read src `length` (1..4096), write 32 bytes dest.
  - HMAC-SHA256: slot valid, length 1..4096, key from vault, write 32 bytes dest.
  - AES-CTR enc/dec: slot valid, key len 16/32, length 1..4096; read src `length`, IV 16 bytes at `src + length`,
    write `length` bytes dest. Payload, IV (`src + length + 16`), and dest ranges are validated with 64-bit
    arithmetic before DMA (implemented); overflow → CRYPTO(4).
  - AES-CMAC: slot valid, key len 16/32, length 0..4096 (zero-length allowed; skips the source read), write 16-byte
    tag dest.
  - ECDSA P-256 verify: slot holds 64-byte raw public key `X||Y`; length must be 96; source buffer = 32-byte hash ||
    64-byte signature `r||s`; `dest_addr` unused; invalid signature → VERIFY(5), DMA failure → CRYPTO(4), unsupported
    → UNSUPP(6) (not reachable in current build).
  - LOAD_KEY: slot 0..15, length 1..64; read key to vault; never write key back/log it.
- Engine wrapper `EngineResult::latency` values are currently not consumed by HSM; timed model uses configured
  `SipTimingParams` (simulation estimates/TBD).

## 8. Validation and error model

- All length/slot/algorithm checks occur before allocation/DMA; guest-controlled allocations bounded by `kMaxBuf`
  (4096) and `kMaxKey` (64); 64-bit range checks for src/IV/dest; DMA/backend failure → CRYPTO(4); invalid signature →
  VERIFY(5); unknown command → BAD_CMD(1).
- Partial output: if DMA write fails midway, bytes may remain; never report OK/DONE; no rollback implied.
- Detailed internal diagnostics via trace only; external result codes unchanged.

## 9. Timing and resource limits

- `T_job = T_setup + T_dma_read + T_processing + T_dma_write + T_completion`; work units per command (e.g. length or
  1 for key load); deterministic ns rounding. Functional zero; Timed waits. `kMaxBuf = 4096`, `kSlots = 16`,
  `kMaxKey = 64` are existing model limits; any new bound documented as model resource limit.

## 10. Reset, IRQ and security

- Reset clears volatile registers/IRQ/security_event and **zeroizes Key Vault** (`OPENSSL_cleanse`), matching QEMU
  SECURE_RESET expectation (key slot invalid; SCP reset persistence handled by QEMU reset-domain gating).
- Temporary key buffers (`key[64]`, `pub[64]`, etc.) cleansed on all exit paths via RAII guard; never log key bytes,
  plaintext, or sensitive payload; software behavioral model only (no tamper/side-channel claims); OTP owned by QEMU.
- IRQ mask bits 0..2; W1C bit 2 also clears `SECURITY_EVENT` bit 0; `on_irq_change` fires on completion/error/alert
  W1C/reset.

## 11. Verification and traceability

- Retain/extend `tests/test_secure.cpp` (`build/test_secure`) KATs: SHA-256, HMAC-SHA256 RFC 4231, AES-CTR enc/dec,
  AES-CMAC, ECDSA valid/invalid, LOAD_KEY, bad slot/length, BootCtrl `hmac_boot` flow, TRNG/SecDebug tests.
- Planned `tests/sip/test_sip.cpp` (`build/test_sip`): command success/failure table, AES IV range overflow,
  zero-length CMAC, busy rejection, reset/zeroization, IRQ mask/latch/W1C/alert + latch retention, no-key-bytes trace,
  timed BUSY/completion time, `hmac_boot` busy/reset rule, BootCtrl/OTP failure mapping, immediate functional
  read-after-write.
- QEMU gates: `/aarch64/autovsoc-v1/secure-systemc-smoke`, `secure-systemc-full`, `secure-systemc-boot-negative`,
  `hsm`, `alert-fanout`, `reset-domains-secure`; traceability in `../verification/requirements-to-tests.md`.

## 12. Limitations, TBDs and change history

- TBD: timed parameter defaults; whether real ECDSA backend detection is ever added.
- Current baseline limitations: synchronous execution, `hmac_boot` overlap undefined.
- Implemented 2026-12-31: AES-CTR 64-bit range validation, AES-CMAC zero-length skip-read, Key Vault
  `OPENSSL_cleanse` + RAII key-buffer cleansing, BootCtrl/RemoteOtp OTP failure propagation (→ BAD_ARG) and digest
  clear at START.
- Change history: 2026-12-31 created; corrections from Opus review (IRQ latch, ECDSA capability policy, AES IV range,
  hmac_boot concurrency, functional completion, bootctrl/OTP hardening); source hardening implemented 2026-12-31.
