# TRNG register map (baseline)

Source of truth: `include/trng_module.h`; QEMU end-to-end evidence: `tests/qtest/autovsoc-v1-test.c`
(`/aarch64/autovsoc-v1/trng`).
Device ID 2, MMIO window `0x2420_0000` size `0x1000`, IRQ wire 3.

## Registers

| Offset | Name | Access | Power-on / after reset | Meaning / side effects |
|---:|---|---|---:|---|
| `0x00` | DATA | RO/R | 0 | read returns next random word only when enabled (`CTRL & 1`), otherwise 0; each enabled read advances/consumes state |
| `0x04` | STATUS | RO | `0x2` by default (`0x0` if `deterministic == false`) | bit 0 enabled (`CTRL & 1`), bit 1 deterministic mode (`deterministic ? 2 : 0`); reset clears `CTRL` but does not change `deterministic` |
| `0x08` | CTRL | RW | 0 | write stores `val & 1` (bit 0 = enable random generation); reads stored value |
| other | reserved | — | 0 | read 0, writes ignored |

## Behaviour

- Constructor: `TrngModule(sc_module_name, uint64_t seed_val = 0x9e3779b97f4a7c15ULL)`;
  `seed` and `deterministic` (default `true`) are public fields.
- `reset()`: `state_ = seed`, `ctrl_ = 0`; `deterministic` is unchanged, so with the default `deterministic = true`
  STATUS reads `0x2` immediately after reset (confirmed by `tests/test_secure.cpp`).
- Deterministic mode (`deterministic == true`, non-production test entropy): xorshift64 sequence per read:
  `x ^= x >> 12; x ^= x << 25; x ^= x >> 27; state_ = x; return (uint32_t)((x * 0x2545F4914F6CDD1DULL) >> 32)`.
- Non-deterministic mode: 4 bytes from `CryptoEngine::random_bytes()` (OpenSSL RNG); a `random_bytes()` failure is
  currently ignored and returns 0 with no error/status indication.
- IRQ wire 3 is driven from `CTRL` bit 0 (`update_irqs()` uses `trng.read_reg(0x08) & 1`) — i.e. the enable
  bit itself, not a data-ready status; verify/preserve in refactor (TRNG stays a separate device, out of SIP).

## Known limitations

- Deterministic mode is not production entropy.
- No IRQ status/enable registers; wire 3 directly reflects `CTRL` bit 0.
- Non-deterministic mode ignores `CryptoEngine::random_bytes()` failure and returns zero (no error/status path).
- Module is header-inline; no timing profile.
