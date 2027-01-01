# Remaining peripherals interface map (Phase 10, hardware-local/test-only)

QEMU remains owner of I2C (`0x2030_0000`), SPI (`0x2040_0000`), GPIO
(`0x2050_0000`), timers (`0x2060_0000`..), WDT (`0x2070_0000`), UART0/1;
test aperture `periph_sc` (`0x22e00000`) is unmapped.

- I2C controller: bus ID, attach target callbacks by 7-bit address, explicit
  ACK/NACK (`I2C_NACK`) and timeout injection (`I2C_TIMEOUT`), transfer/nack/
  timeout counters, reset.
- SPI / Octal-SPI controller: line count 1/2/4/8, bounded 4 KiB transfers,
  device callback full-duplex, explicit NO_DEVICE/BAD_FRAME/SPI_ERROR, reset.
- GPIO: 32 pins, direction/output/input, high/low/rising/falling/both IRQ
  triggers, IRQ status W1C/irq, per-pin function label, reset.
- Watchdog: timeout/window configuration, enable/kick/advance, window violation
  and timeout ask Phase 7 `ResetDomainController` to reset only its configured
  domain; counters/reset.
- System timer: configured period/one-shot, start/stop/poll using Phase 7
  `GlobalTimestamp` only (no host wall clock/duplicate timer authority).
- PinMux: 32 pins, one function per pin and one pin per function with explicit
  `PIN_CONFLICT`/`FUNCTION_CONFLICT` detection and reset.
- IO-DMAC: 4-channel wrapper over Phase 7 `SystemDmac` via shared fabric
  (logical master 8 / StreamID 0x0b0); no duplicate DMAC.
