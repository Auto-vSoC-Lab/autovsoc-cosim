# Phase 3 — LDC hardware IP refactor

Status: implemented (2026-12-31; `test_ldc` passes, QEMU `video-systemc`/`ldc`/`video-systemc-pipeline` pass)
Depends on: Phase 1 common infrastructure; Phase 2 pattern established; Phase 0 golden vectors.

## Goal

Turn `LdcModule` into an independent SystemC hardware subsystem: register bank, job controller, bounded input/output DMA,
coordinate generator, bilinear interpolation engine, timing model and IRQ controller. Preserve device ID 6, window
`0x2220_0000`/`0x1000`, IRQ wire 7, register map, mode 0 identity and mode 1 radial Q16.16 semantics.

## Files

```text
include/ips/ldc/ldc_registers.h
include/ips/ldc/ldc_coordinate.h
include/ips/ldc/ldc_interpolation.h
include/ips/ldc/ldc_ip.h
src/ips/ldc/ldc_registers.cpp
src/ips/ldc/ldc_ip.cpp
include/ldc_module.h          # thin compatibility wrapper including ips/ldc/ldc_ip.h
tests/ldc/test_ldc.cpp        # build/test_ldc
tests/vectors/ldc_*.bin       # Phase 0 golden data
```

Keep class name `LdcModule` (alias `LdcIp` allowed).

## Register bank (`LdcRegisterBank`)

Preserve existing offsets/policies exactly (from `include/ldc_module.h`):

| Offset | Name | Access | Behaviour |
|---:|---|---|---|
| `0x00` | SRC_ADDR | RW | source frame base |
| `0x04` | DEST_ADDR | RW | destination frame base |
| `0x08` | SRC_W | RW | source width (1..`max_dim`) |
| `0x0c` | SRC_H | RW | source height |
| `0x10` | DEST_W | RW | destination width |
| `0x14` | DEST_H | RW | destination height |
| `0x18` | SRC_STRIDE | RW | bytes per source row, `>= src_w * 3` |
| `0x1c` | DEST_STRIDE | RW | bytes per dest row, `>= dest_w * 3` |
| `0x20` | FORMAT | RW | currently only 0 = RGB888 |
| `0x24` | MODE | RW | 0 = no radial distortion (normalized mapping; exact identity only when source and destination dimensions match), 1 = radial correction |
| `0x28` | K1 | RW | signed Q16.16 coefficient (stored raw u32, interpreted `(int32_t)/65536.0`) |
| `0x2c` | K2 | RW | signed Q16.16 coefficient |
| `0x30` | START | WO | triggers job |
| `0x34` | STATUS | RO | bit 0 DONE, bit 1 ERROR |
| `0x38` | IRQ_ENABLE | RW | bits 0..1 |
| `0x3c` | IRQ_STATUS | RO | bits 0..1 latched |
| `0x40` | IRQ_CLEAR | W1C | clears matching irq_status bits |
| other | reserved | — | read 0, writes ignored |

`kMaxDim = 256` preserved; reset clears all registers/status/irq.

## Internal components

### `LdcJobController`

- Same state machine/generation pattern as ISP: START when idle latches immutable `LdcJobContext { src_addr, dest_addr, src_w, src_h, dest_w, dest_h, src_stride, dest_stride, format, mode, k1, k2, generation }`; START while BUSY rejected/ignored without mutating active job; completion publishes memory output then status/IRQ then callback; reset cancels and rejects stale completions. START sets operation `STATUS = 0` but MUST NOT clear latched `IRQ_STATUS` — only W1C (`0x40`) or reset clears it; prior DONE may coexist with later ERROR.

### `LdcInputDma` / `LdcOutputDma`

- Use common `DmaChannel` (default chunk 4096).
- Validation before allocation (all 64-bit safe):
  - `mem != nullptr`;
  - `format == 0`, `mode <= 1`;
  - all four dimensions `1..max_dim` (256);
  - `src_stride >= src_w * 3`, `dest_stride >= dest_w * 3`;
  - `src_stride`, `dest_stride` bounded by configurable max stride;
  - `(uint64_t)src_stride * src_h <= ldc_max_frame_bytes`, `(uint64_t)dest_stride * dest_h <= ldc_max_frame_bytes` (default `ldc_max_frame_bytes = 1 MiB`, ≥ 256×256×4 worst case; configurable);
  - `src_addr + src_stride * src_h <= 2^32` and `dest_addr + dest_stride * dest_h <= 2^32`.
- `max_dim`, `max_stride`, `ldc_max_frame_bytes` are configurable simulation-model resource limits, not existing hardware ABI guarantees; document defaults, map rejects to existing ERROR status, and keep all qtest configurations accepted. Input DMA failure aborts before output; output DMA failure after partial writes reports ERROR and never DONE (already-written guest bytes may remain; no rollback implied).
- Read the full source frame (`src_stride * src_h` bytes) into a bounded local buffer via input DMA (document footprint: ≤ max frame bytes; future tiled/cache extension point).
- Input DMA failure aborts job before any output write.
- Destination buffer sized `dest_stride * dest_h`, zero-initialized so destination padding is deterministic.
- Output DMA writes the whole destination buffer (`dest_stride * dest_h`) to `dest_addr` (preserves existing single full-buffer write behaviour, batched not per pixel); write failure → error status/IRQ, no partial frame success.

### `LdcCoordinateGenerator`

- Pure, independently testable component; exact existing math:
  - `cxs = src_w / 2.0`, `cys = src_h / 2.0`, `cxd = dest_w / 2.0`, `cyd = dest_h / 2.0`;
  - for each destination pixel `(dx, dy)`: `nx = (dx + 0.5 - cxd) / cxd`, `ny = (dy + 0.5 - cyd) / cyd`;
  - mode 0: `scale = 1.0` (no radial distortion; normalized mapping — exact identity only when `SRC_W == DEST_W`, `SRC_H == DEST_H`, and strides match; otherwise a normalized resize);
  - mode 1: `r2 = nx*nx + ny*ny`, `scale = 1.0 + k1*r2 + k2*r2*r2`, with `k1 = (double)k1_raw/65536.0`, `k2 = (double)k2_raw/65536.0`;
  - source coordinate: `sx = nx * scale * cxs + cxs - 0.5`, `sy = ny * scale * cys + cys - 0.5`.
- No interpolation logic inside; returns `(sx, sy)`.

### `LdcInterpolationEngine` (`LdcPixelSampler`)

- Exact existing edge/bilinear semantics from `LdcModule::sample()`:
  - clamp `sx` to `[0, src_w-1]`, `sy` to `[0, src_h-1]`;
  - `x0 = floor(sx)`, `y0 = floor(sy)` (clamped), `x1 = min(x0+1, src_w-1)`, `y1 = min(y0+1, src_h-1)`;
  - `wx = sx - x0`, `wy = sy - y0`;
  - per channel: bilinear blend of 4 samples, `lround`, clamp to `[0,255]`;
  - RGB888 byte layout preserved (channel index 0..2 at `x*3 + c`).
- Tested independently with small known images.

### `LdcTimingModel`

- `T_job = T_setup + T_dma_read + T_processing + T_dma_write + T_completion`; DMA per bytes; processing work units = `dest_w * dest_h` (or per-row; document and keep deterministic); same functional-zero/timed-wait policy as ISP.

### `LdcModule`

- `SC_THREAD(job_worker)` + command event; write `0x30` schedules job and returns (functional profile must complete visibly before return per D1; timed profile returns with BUSY observable).
- Public API preserved: `read_reg/write_reg/reset/irq`, plus `state()`, `last_error()`, `last_job_time()`; `on_irq_change` callback setter/hook for completion/error/W1C/reset.
- Constructor: `LdcModule(sc_module_name, SecureMemory*, const LdcTimingParams* = nullptr, TraceSink* = nullptr)`.
- Top passes `ldc_mem` → QEMU master 3; Phase 3 wires `on_irq_change` to `AutoVSocCosimTop::update_irqs()` (wire 7) event-driven; Phase 5 only verifies/document.

## Tests (`tests/ldc/test_ldc.cpp`)

- Identity output equals input for valid dimensions (including 8×8, stride 24 matching QEMU qtest).
- Identity stride/padding: padding bytes zero; source padding ignored; first/last pixels.
- Radial output golden (Phase 0 vector, e.g. 8×8 `k1=-8192`, `k2=0`; plus a non-zero `k2` case).
- Bilinear interpolation subtests: 2×2 and 3×3 images with distinct values, channel-by-channel checks, rounding, right/bottom edge clamps, out-of-range coordinate clamping.
- Coordinate generator unit tests: centre/corner coordinates, mode 0 vs mode 1, Q16.16 conversion.
- Invalid: mode 2, format 1, zero/257 dims, small stride, stride above max, frame exceeding `ldc_max_frame_bytes`, address overflow, missing memory.
- DMA input failure and output failure (mock memory failing ranges): error status/IRQ, no DONE.
- START while BUSY: rejected/ignored, active context unchanged, original output correct.
- Reset during active timed job: no stale completion/IRQ, output not marked done.
- Status/IRQ: mask, latch, W1C, level; callback; IRQ latch retention (new START leaves prior IRQ_STATUS set; prior DONE coexists with later ERROR until W1C; reset clears).
- Timed profile: BUSY observable before completion; completion time matches expected modeled time; output written before IRQ; callback updates IRQ event-driven.
- Functional profile default: immediate read-after-write check — after START write returns, next MMIO read observes DONE/result/IRQ (no polling/extra sc_start in QEMU); zero-time standalone test driven by sc_start if needed.
- Trace events when enabled.

## Verification / gate

- `build/test_ldc` passes.
- QEMU qtest with fresh binary: `/aarch64/autovsoc-v1/video-systemc`, `/aarch64/autovsoc-v1/ldc` (and `video-systemc-pipeline`) pass with default functional profile; immediate read-after-write status/IRQ check verified before gate; existing `test_secure` passes.
