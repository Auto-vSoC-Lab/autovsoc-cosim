# TRNG hardware IP specification

Status: baseline documented; target = unchanged separate device (out of SIP scope)
Date: 2026-12-31
Implementation files: `include/trng_module.h` (header-inline)
Normative register map: `../register-maps/trng.md`
Device ID 2, MMIO base `0x2420_0000`, size `0x1000`, IRQ wire 3.

## 1. Identity and compatibility

- Separate Remote-Port device; do not merge into SIP or change device ID/window/IRQ wire.
- Public class `TrngModule`; constructor `(sc_module_name, uint64_t seed = 0x9e3779b97f4a7c15ULL)`; public `seed`,
  `deterministic` (default true).

## 2. Scope and fidelity

- Functional TRNG model: deterministic seeded test mode (non-production) and non-deterministic OpenSSL RNG mode.
- No timing profile, no IRQ status/enable registers (wire 3 directly reflects `CTRL` bit 0).

## 3. External interfaces / register contract

- Registry map: DATA `0x00` (read advances/consumes when enabled, else 0), STATUS `0x04` (bit 0 enabled, bit 1
  deterministic; power-on/reset default `0x2` because `deterministic == true`), CTRL `0x08` (write `val & 1`), reserved
  read 0/write ignore.

## 4. State/behavior

- `reset()`: `state_ = seed`, `ctrl_ = 0`; does not change `deterministic`.
- Deterministic mode: xorshift64 sequence per enabled DATA read:
  `x ^= x >> 12; x ^= x << 25; x ^= x >> 27; state_ = x; return (uint32_t)((x * 0x2545F4914F6CDD1DULL) >> 32)`.
- Non-deterministic mode: 4 bytes from `CryptoEngine::random_bytes()`; current code ignores RNG failure and returns 0
  (known limitation; no error/status path).

## 5. Verification / limitations

- Existing test: `tests/test_secure.cpp` verifies post-reset STATUS=2, deterministic repeatability, enable gating.
- Limitations: deterministic mode is not production entropy; RNG failure masked; header-inline; no timing.
- Change history: 2026-12-31 status reset column corrected (`0x2` default deterministic) per Opus review.
