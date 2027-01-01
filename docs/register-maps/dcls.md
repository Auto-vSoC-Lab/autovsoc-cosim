# DCLS register map (Phase 9, hardware-local/test-only)

Not a QEMU-visible ABI; test aperture `sail_sc` (`0x22b00000`) is unmapped.
QEMU owns the 2× Cortex-R52 domains; DCLS is an abstract functional comparator,
not vendor lockstep or real R52 instruction comparison.

- Level 1 (`Dcls`): configure compare width (1..64 bits), compare points
  (1..1024), reaction LOG_ONLY/IRQ/ISOLATE/RESET_DOMAIN/SAFE_STATE; compare
  `(primary, secondary)` samples with input kind INSTRUCTION_RESULT/BUS/
  PERIPHERAL; first mismatch latches `{point_index, kind, primary, secondary,
  xor_value}` and reaction callback; mismatch counter; clear/ack.
- Level 2 real-CPU observation/injection: `enable_level2_real_cpu()` returns
  explicit `UNSUPPORTED` (no validated QEMU R52 observation interface);
  `level2_supported()==false`, `achieved_level()==1`.
