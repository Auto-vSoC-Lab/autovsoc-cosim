# Remaining peripherals specification (Phase 10, reduced)

Status: implemented/verified reduced models (2027-01-01), hardware-local/test-only.
QEMU remains owner of all existing guest-visible peripheral windows; test
aperture `periph_sc` is unmapped. Implementations: `ips/peripheral/*`; map in
`docs/register-maps/peripherals.md`.

## Scope

- I2C (1-2 buses), SPI/Octal-SPI abstraction, GPIO (32 pins, IRQ/W1C, pin
  functions), watchdog (timeout/window → Phase 7 ResetDomainController only for
  configured domain), timer using Phase 7 GlobalTimestamp only, pinmux conflict
  detection, IO-DMAC wrapper over Phase 7 SystemDmac via shared fabric.
- All unsupported operations/configurations return explicit errors; no fake
  success; clock/reset/power/timestamp/IRQ come from Phase 7 (single owner).

## Tests

`tests/peripheral/test_peripheral.cpp` (`build/test_peripheral`): I2C ACK/NACK/
timeout/reset; SPI/Octal configure/transfer/errors/reset; GPIO direction/
output/input/IRQ triggers/W1C/pin function/reset; watchdog window violation/
timeout/domain-isolated reset/counters; timer from SystemC timestamp; pinmux
conflict detection; IO-DMAC fabric transfer.

## Limits

- Reduced protocol-level peripherals; no QEMU-visible owner migration; no vendor
  electrical/analog/WDT window calibration claims; QEMU-native fallback remains
  the documented single owner.
