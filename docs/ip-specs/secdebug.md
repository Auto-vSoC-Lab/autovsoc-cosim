# SecDebug hardware IP specification

Status: baseline documented; target = unchanged separate device (out of SIP scope)
Date: 2026-12-31
Implementation files: `include/secdebug_module.h` (header-inline)
Normative register map: `../register-maps/secdebug.md`
Device ID 3, MMIO base `0x2430_0000`, size `0x1000`, IRQ wire 4.

## 1. Identity and compatibility

- Separate Remote-Port device; do not merge into SIP or change device ID/window/IRQ wire.
- Public class `SecdebugModule`; lifecycle states `LIFECYCLE_OPEN=0`, `PROVISIONED=1`, `LOCKED=2`, `RMA=3`.

## 2. Scope and fidelity

- Functional lifecycle/debug-enable state model. No timing profile, no separate IRQ status/enable registers.

## 3. External interfaces / register contract

- STATE `0x00` RO; TRANSITION `0x04` WO (write advances only when `val == state + 1 && state < RMA`; reads return 0);
  DEBUG_ENABLE `0x08` RW (`val & 1` only while `state < LOCKED`); STATUS `0x0c` RO bits: 0 debug_enable, 1
  `state >= LOCKED`, 2 `state == RMA`; reserved read 0/write ignore.
- Entering `LOCKED` or `RMA` clears `debug_enable`.

## 4. Reset and persistence

- `reset()` is a no-op: lifecycle state and debug enable persist across SCP/SECURE resets (QEMU qtest expects lifecycle
  survival). Power-on defaults are `STATE=0`, `DEBUG_ENABLE=0`, `STATUS=0`; not reset values.
- IRQ wire 4 is driven by `state() >= 2` (LOCKED/RMA), not a register bit.

## 5. Verification / limitations

- Existing test: `tests/test_secure.cpp` lifecycle progression and debug gating; QEMU `secdebug`/reset-domain tests.
- Limitations: header-inline, no timing, transition not reversible.
- Change history: 2026-12-31 reset/power-on columns clarified (reset is no-op) per Opus review.
