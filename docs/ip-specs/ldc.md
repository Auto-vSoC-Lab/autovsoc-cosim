# LDC hardware IP specification

Status: implemented (2026-12-31; baseline captured in `../register-maps/ldc.md`)
Date: 2026-12-31
Implementation files: `include/ips/ldc/*`, `src/ips/ldc/*`; compatibility wrapper `include/legacy/ldc_module.h`
QEMU references: `tests/qtest/autovsoc-v1-test.c` (`ldc`, `video-systemc-pipeline`)
Normative register map: `../register-maps/ldc.md`
Related: `../architecture/timing-and-reset.md`, `../architecture/terminology.md`

## 1. Identity and compatibility

- Remote-Port device ID 6; MMIO base `0x2220_0000`, size `0x1000`; IRQ wire 7.
- Public class `LdcModule` (alias `LdcIp` allowed); reset domain device ID 6.
- Freeze: register offsets `0x00..0x40`, RGB888 format 0, mode 0/1, Q16.16 K1/K2 interpretation, DMA master ID 3.

## 2. Scope and fidelity

- Current baseline: sync identity/normalized mode 0 and radial mode 1 bilinear correction; `kMaxDim = 256`.
- Target: LDC hardware subsystem (register bank, job controller, bounded input/output DMA, coordinate generator,
  bilinear interpolation engine, timing model, IRQ controller); Functional default immediate completion; Timed opt-in.
- Non-goals: mesh/LUT modes, new calibration features, cycle-accurate pipeline claims.

## 3. External interfaces

- MMIO 32-bit aligned little-endian register target (see register map).
- DMA/guest-memory via `SecureMemory*` (top passes `ldc_mem` → QEMU master 3).
- IRQ output level `(irq_status & irq_enable) != 0` on wire 7; `on_irq_change` callback to top.
- Reset via `reset()`; timing via `LdcTimingParams`/`SocConfig` (estimates/TBD).

## 4. Register and command contract

- Normative ABI: `../register-maps/ldc.md` (SRC/DEST addr, four dims, strides, FORMAT, MODE, K1/K2, START WO `0x30`,
  STATUS RO `0x34`, IRQ_ENABLE `0x38`, IRQ_STATUS `0x3c`, IRQ_CLEAR W1C `0x40`; reserved read 0/write ignore).
- Publication order: output memory write → STATUS DONE → IRQ_STATUS DONE → `on_irq_change` (error path ERROR bit).
- IRQ latch retention: START clears STATUS to 0 but MUST NOT clear IRQ_STATUS; W1C/reset only; prior DONE may coexist
  with later ERROR.

## 5. State machine and sequencing

- **Current baseline:** `run()` executes inline in `write_reg(0x30)`; no BUSY state.
- **Target:** `IpJobState` + generation counter + immutable `LdcJobContext` (addresses, four dims, strides, format,
  mode, k1, k2, generation). START while BUSY rejected/ignored without mutating active context; trace
  `JobRejectedBusy`.
- Functional profile (normative): START write returns only after DONE/ERROR, STATUS, output memory, IRQ visible to
  next MMIO transaction.
- Timed profile: START returns with internal BUSY observable; worker waits modeled delays; completion event-driven.
- Reset: bump generation, cancel active job, clear regs/status/IRQ, callback; no stale IRQ/completion.

## 6. Internal architecture and data path

Target components: `LdcRegisterBank`; `LdcJobController`; `LdcInputDma`/`LdcOutputDma` (common `DmaChannel`);
`LdcCoordinateGenerator`; `LdcPixelSampler`/`LdcInterpolationEngine`; `LdcTimingModel`;
`LdcInterruptController` (`IrqController`, done 0/error 1).

## 7. Functional semantics

- Format 0 RGB888: 3 bytes `[R,G,B]` per pixel.
- Coordinate generation (exact baseline contract): `cxs=SRC_W/2.0`, `cys=SRC_H/2.0`, `cxd=DEST_W/2.0`, `cyd=DEST_H/2.0`;
  `nx=(dx+0.5-cxd)/cxd`, `ny=(dy+0.5-cyd)/cyd`; mode 0 `scale=1.0` (no radial distortion; normalized mapping — identity
  only when source and destination dimensions/strides match, otherwise normalized resize); mode 1
  `r2=nx*nx+ny*ny`, `scale=1.0+k1*r2+k2*r2*r2`, `k1=(int32)K1/65536.0`, `k2=(int32)K2/65536.0`;
  `sx=nx*scale*cxs+cxs-0.5`, `sy=ny*scale*cys+cys-0.5`.
- Bilinear sampling (exact baseline): clamp `sx,sy` to `[0, dim-1]`; `x0=floor(sx)`, `y0=floor(sy)`,
  `x1=min(x0+1,SW-1)`, `y1=min(y0+1,SH-1)`; `wx=sx-x0`, `wy=sy-y0`; per channel RGB bilinear blend, `lround`, clamp
  `[0,255]`.
- Buffer model: read full source buffer (`SRC_STRIDE * SRC_H`) into bounded local buffer; destination buffer
  (`DEST_STRIDE * DEST_H`) zero-initialized; write full destination buffer; padding bytes deterministic zero.
- Golden vectors: `tests/vectors/ldc_identity_{src,dst}.bin` (8×8 stride 24), `ldc_radial_{src,dst}.bin`
  (8×8 stride 24, K1=-8192 Q16.16, K2=0) — do not regenerate.

## 8. Validation and error model

- Current baseline checks: `mem != null`, format 0, mode ≤1, dims 1..256, `SRC_STRIDE >= SRC_W*3`,
  `DEST_STRIDE >= DEST_W*3`, 64-bit address+stride*h ≤ `2^32`. Failure → STATUS ERROR + IRQ error, no memory access.
- Target adds before allocation: configurable `max_dim`, `max_stride`, `ldc_max_frame_bytes` (proposed default 1 MiB,
  model resource limits, not hardware ABI); total source/dest bytes ≤ limits; overflow-safe 64-bit arithmetic; map
  rejects to existing ERROR bit; detailed causes trace only.
- Input DMA failure → abort before output write, ERROR; output DMA failure → ERROR, never DONE; already-written guest
  bytes may remain (no rollback implied).

## 9. Timing and resource limits

- `T_job = T_setup + T_dma_read + T_processing + T_dma_write + T_completion`; DMA per bytes; processing per dest
  pixels work units; deterministic ns rounding; estimates/TBD. Functional zero; Timed waits.
- Buffer footprint documented: source + destination buffers bounded by `ldc_max_frame_bytes` (default ≤ 1 MiB; worst
  case 256×256×4 ≈ 256 KiB). Common DMA chunk default 4096 bytes.

## 10. Reset, IRQ and security

- No sensitive data; trace must not dump frame payloads by default.
- Reset clears regs/status/IRQ; `on_irq_change` on completion/error/W1C/reset.

## 11. Verification and traceability

- Planned `tests/ldc/test_ldc.cpp` (`build/test_ldc`): identity output equals input (equal dims), normalized-resize
  behavior for unequal dims (mode 0), stride/padding, radial golden, bilinear subtests (2×2/3×3, edge clamps),
  coordinate generator unit tests, invalid mode/format/dims/stride/frame-size/overflow, DMA failures, START while BUSY,
  IRQ mask/latch/W1C + latch retention, timed BUSY/completion time, reset during active job, immediate functional
  read-after-write, trace.
- QEMU gates: `/aarch64/autovsoc-v1/video-systemc`, `video-systemc-pipeline`, `ldc`; traceability in
  `../verification/requirements-to-tests.md`.

## 12. Limitations, TBDs and change history

- TBD: timed parameter defaults; exact `max_stride` and `ldc_max_frame_bytes` defaults (configurable simulation-model
  limits; confirm qtest configs remain accepted).
- Current baseline limitations: inline sync execution, unbounded guest-controlled stride allocation, whole-frame
  buffer model.
- Change history: 2026-12-31 created; mode 0 renamed no-radial-distortion normalized mapping per Opus review.
