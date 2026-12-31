# BootCtrl hardware IP specification

Status: implemented (2026-12-31; separate device + OTP failure propagation/digest policy)
Date: 2026-12-31
Implementation files: `include/devices/bootctrl_module.h`, `src/devices/bootctrl_module.cpp`, `RemoteOtp` in `src/bridge_tlm.h`
Normative register map: `../register-maps/bootctrl.md`
Device ID 4, MMIO base `0x1000_8000`, size `0x1000`, IRQ wire 5.

## 1. Identity and compatibility

- Separate Remote-Port device; depends on `HsmModule::hmac_boot(0, digest, 32, out)` (Key Vault slot 0) and
  `OtpTarget` (`RemoteOtp` at QEMU `0x2410_0000`, `RemoteMemory` master 0).
- Public class `BootctrlModule`; wire 5 = `irq()` = IRQ_STATUS bit 0.

## 2. Register contract

- See `../register-maps/bootctrl.md`: IMAGE_ADDR `0x00`, IMAGE_LEN `0x04`, START `0x08` WO (reads 0), RESULT `0x0c`,
  RELEASE `0x10`, OTP_COUNTER `0x14` computed from OTP word 15, IMAGE_COUNTER `0x18`, DIGEST `0x20..0x3c`,
  IRQ_STATUS `0x44`, IRQ_CLEAR `0x48` W1C (reads 0).
- Results 0 PASS, 1 SIG_FAIL, 2 ROLLBACK, 3 REVOKED, 4 LIFECYCLE_DENY, 5 BAD_ARG. OTP word 14 bit 0 revocation,
  word 15 lower 24 bits rollback counter; max image 65536; max rollback counter 24.

## 3. Behavior (current baseline)

- `write_reg(0x08)` runs synchronously: clears `release_` and `irq_status_` (BootCtrl differs from ISP/LDC/HSM;
  clears its IRQ at start), validates length/address, reads image + 32-byte tag, SHA-256, `hmac_boot` compare tag
  (→ SIG_FAIL), revoked OTP (→ REVOKED), RMA lifecycle (→ LIFECYCLE_DENY), counter >24 (→ BAD_ARG), counter ≤ stored
  (→ ROLLBACK), programs OTP rollback bits, PASS → `RELEASE=7`. Non-PASS latches IRQ_STATUS bit 0.
- Reset clears config/result/release/IRQ/digest; OTP is QEMU-owned and unaffected. SCP reset keeps BootCtrl config;
  SECURE_RESET clears it (QEMU reset-domain gating).

## 4. Hardening implemented (2026-12-31)

- **OTP failure propagation:** `OtpTarget::read_word(idx, &val)` and `or_bits(idx, bits)` return `bool`;
  `RemoteOtp` propagates transfer failures (no substitution of 0). Any OTP read/burn failure in `run()` maps to the
  existing `BAD_ARG (5)` result with `RELEASE = 0`; no new ABI bit or result code.
- **Digest clearing:** `run()` clears `digest_` at START, so an early failure leaves `0x20..0x3c` at zero.
- Tests added in `tests/test_secure.cpp`: OTP read failure injection → BAD_ARG, digest cleared after early failure.
- Remaining Phase 4/5 work: reset-domain persistence test and secure-boot qtests (`secure-boot*`,
  `reset-domains-secure`).
- Change history: 2026-12-31 created; reset columns/OTP failure/digest policy added per Opus review; OTP
  propagation and digest clear implemented 2026-12-31.
