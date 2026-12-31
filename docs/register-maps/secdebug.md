# SecDebug register map (baseline)

Source of truth: `include/secdebug_module.h`; QEMU end-to-end evidence: `tests/qtest/autovsoc-v1-test.c`
(`/aarch64/autovsoc-v1/secdebug`, reset-domain tests).
Device ID 3, MMIO window `0x2430_0000` size `0x1000`, IRQ wire 4.

## Lifecycle states

| Value | Name | Meaning |
|---:|---|---|
| 0 | `LIFECYCLE_OPEN` | reset state |
| 1 | `LIFECYCLE_PROVISIONED` | provisioned |
| 2 | `LIFECYCLE_LOCKED` | locked (debug disabled on entry) |
| 3 | `LIFECYCLE_RMA` | RMA (debug disabled on entry) |

## Registers

The Reset column shows power-on defaults only: `SecdebugModule::reset()` is a no-op, so module reset retains the
previous lifecycle state and debug enable (QEMU qtest expects lifecycle to survive SCP and SECURE resets).

| Offset | Name | Access | Power-on | Meaning / side effects |
|---:|---|---|---:|---|
| `0x00` | STATE | RO | 0 | current lifecycle state |
| `0x04` | TRANSITION | WO | — | write advances state only when `val == state + 1 && state < LIFECYCLE_RMA`; on entering state `>= LOCKED (2)`, `debug_enable` is forced to 0; reads return 0 |
| `0x08` | DEBUG_ENABLE | RW | 0 | read returns stored value; write `val & 1` accepted only when `state < LOCKED` |
| `0x0c` | STATUS | RO | 0 | bit 0 debug_enable, bit 1 `state >= LOCKED`, bit 2 `state == RMA` |
| other | reserved | — | 0 | read 0, writes ignored |

## Behaviour

- `reset()` is a no-op: lifecycle state and debug enable persist across non-system reset (QEMU qtest expects
  lifecycle to survive SCP and SECURE resets). The power-on columns above are not reset values; register reads
  after reset return the retained state/status values.
- `state()` accessor returns the lifecycle value; `debug_enabled()` returns `debug_enable_ != 0`.
- IRQ wire 4 is driven as `secdebug.state() >= 2` (LOCKED or RMA), not from a register bit.
- Transitions are monotonic (one step at a time); writes with other values are ignored.

## Known limitations

- Header-inline; no timing profile; no separate IRQ status/enable registers.
- Kept separate from SIP per specification (do not merge device IDs/windows/reset contract).
