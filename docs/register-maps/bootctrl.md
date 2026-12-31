# BootCtrl register map (baseline)

Source of truth: `include/bootctrl_module.h`, `src/bootctrl_module.cpp`;
QEMU end-to-end evidence: `tests/qtest/autovsoc-v1-test.c` (`secure-boot*`, reset-domain tests).
Device ID 4, MMIO window `0x1000_8000` size `0x1000`, IRQ wire 5.
Depends on `HsmModule::hmac_boot(slot, msg, len, out)` for boot HMAC verification and on `OtpTarget`.

## Register map

| Offset | Name | Access | Reset | Meaning / side effects |
|---:|---|---|---:|---|
| `0x00` | IMAGE_ADDR | RW | 0 | image base address in guest memory |
| `0x04` | IMAGE_LEN | RW | 0 | image length in bytes |
| `0x08` | START | WO | — | write triggers `run()` synchronously; reads return 0 |
| `0x0c` | RESULT | RO | 0 | result code, see below |
| `0x10` | RELEASE | RO | 0 | 7 on successful boot verification, else 0 |
| `0x14` | OTP_COUNTER | RO | computed | popcount of OTP rollback word (`otp->read_word(15, &v) & 0xffffff`), computed on every read; returns 0 when OTP word 15 is blank or the OTP read fails; unaffected by module reset |
| `0x18` | IMAGE_COUNTER | RW | 0 | anti-rollback image counter |
| `0x20`..`0x3c` | DIGEST | RO | 0 | 8 words (32 bytes) of SHA-256 image digest, little-endian word packing; `run()` clears it at START and module reset clears it to 0 (early failure leaves digest zero) |
| `0x44` | IRQ_STATUS | RO | 0 | bit 0 error/result-not-pass indicator |
| `0x48` | IRQ_CLEAR | W1C | 0 | write 1 clears IRQ_STATUS bit 0; reads return 0 |
| other | reserved | — | 0 | read 0, writes ignored |

## Result codes

| Code | Name | Meaning |
|---:|---|---|
| 0 | `AUTOVSOC_BOOT_RESULT_PASS` | verification passed; `RELEASE = 7` |
| 1 | `AUTOVSOC_BOOT_RESULT_SIG_FAIL` | digest/HMAC mismatch or HSM HMAC unavailable |
| 2 | `AUTOVSOC_BOOT_RESULT_ROLLBACK` | `IMAGE_COUNTER <= OTP_STORED_COUNTER` |
| 3 | `AUTOVSOC_BOOT_RESULT_REVOKED` | OTP hardware-revocation word 14 bit 0 set |
| 4 | `AUTOVSOC_BOOT_RESULT_LIFECYCLE_DENY` | SecDebug lifecycle state is RMA |
| 5 | `AUTOVSOC_BOOT_RESULT_BAD_ARG` | invalid length/address, counter > 24, or other argument failure |

## Execution semantics (`write_reg(0x08)`)

1. Clear `release_`, `irq_status_` and `digest_`. Failure (`BAD_ARG`) if `mem` or `otp` is null.
2. Failure (`BAD_ARG`) if `IMAGE_LEN == 0 || IMAGE_LEN > 65536 || IMAGE_ADDR + IMAGE_LEN + 32 > 2^32`.
3. Read `IMAGE_LEN` bytes from `IMAGE_ADDR` and a 32-byte tag at `IMAGE_ADDR + IMAGE_LEN` via `SecureMemory`.
   Any read failure → `BAD_ARG`.
4. SHA-256 over the image into `digest_`; failure → `BAD_ARG`.
5. HMAC-SHA256 with Key Vault slot 0 key over the 32-byte digest via `hsm->hmac_boot(0, digest_, 32, hmac)`;
   missing HSM/key or tag mismatch → `SIG_FAIL (1)`.
6. If OTP word 14 read fails → `BAD_ARG (5)`; if bit 0 set → `REVOKED (3)`.
7. If `secdebug` present and state == RMA → `LIFECYCLE_DENY (4)`.
8. If `IMAGE_COUNTER > 24` → `BAD_ARG (5)`.
9. If OTP word 15 read fails → `BAD_ARG (5)`; if `IMAGE_COUNTER <= stored OTP counter` → `ROLLBACK (2)`.
10. Programme OTP rollback bits `stored .. IMAGE_COUNTER-1` via `otp->or_bits(15, 1u << i)`; any burn failure →
    `BAD_ARG (5)`.
11. `RELEASE = 7`, `RESULT = 0`.
12. If result != PASS → `IRQ_STATUS |= 1`. `irq()` = `(IRQ_STATUS & 1) != 0`; wire 5.

OTP constants: hardware revocation word index 14 (bit 0), rollback counter word index 15 (lower 24 bits).
Max image length 65536; max rollback counter 24.

**IRQ and digest policy:** `run()` clears `release_`, `irq_status_` and `digest_` at start (BootCtrl differs from
ISP/LDC/HSM here in clearing its IRQ latch). An early failure therefore leaves the digest registers at zero.

**OTP failure handling:** `OtpTarget::read_word(idx, &val)` and `OtpTarget::or_bits(idx, bits)` return `bool`.
Any OTP read, revocation read, stored-counter read, or burn failure in `run()` maps to `BAD_ARG (5)` and
`RELEASE = 0` (no new result code or ABI bit). `RemoteOtp` propagates transfer failures instead of substituting 0.

## Reset

`reset()` clears `IMAGE_ADDR`, `IMAGE_LEN`, `IMAGE_COUNTER`, `RESULT`, `RELEASE`, `IRQ_STATUS`, and the 32-byte
digest. OTP state is owned by QEMU (via `RemoteOtp` at `0x2410_0000`) and is not reset here.
QEMU qtest expectations: SCP reset keeps BootCtrl config; SECURE_RESET clears it.

## Known limitations

- Entire verification inline inside `write_reg(0x08)`.
- `RemoteOtp` issues 4-byte reads/writes to OTP device `0x2410_0000` (`DATA` 0x00, `ADDR` 0x04, `BURN` 0x08)
  over `RemoteMemory` master 0; OTP itself is owned by QEMU, not SystemC.
- OTP transport failures map to the existing `BAD_ARG (5)` result; no new result code or ABI bit is defined.
- Kept separate from SIP per specification.
