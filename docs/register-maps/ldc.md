# LDC register map (baseline)

Source of truth: `include/ldc_module.h`; QEMU end-to-end evidence: `tests/qtest/autovsoc-v1-test.c`
(`/aarch64/autovsoc-v1/ldc`, `/aarch64/autovsoc-v1/video-systemc-pipeline`).
Device ID 6, MMIO window `0x2220_0000` size `0x1000`, IRQ wire 7.

## Registers

| Offset | Name | Access | Reset | Meaning / side effects |
|---:|---|---|---:|---|
| `0x00` | SRC_ADDR | RW | 0 | source frame base (32-bit guest address) |
| `0x04` | DEST_ADDR | RW | 0 | destination frame base |
| `0x08` | SRC_W | RW | 0 | source width, 1..`kMaxDim` (256) |
| `0x0c` | SRC_H | RW | 0 | source height |
| `0x10` | DEST_W | RW | 0 | destination width |
| `0x14` | DEST_H | RW | 0 | destination height |
| `0x18` | SRC_STRIDE | RW | 0 | bytes per source row, `>= SRC_W * 3` |
| `0x1c` | DEST_STRIDE | RW | 0 | bytes per dest row, `>= DEST_W * 3` |
| `0x20` | FORMAT | RW | 0 | currently only 0 = RGB888 |
| `0x24` | MODE | RW | 0 | 0 = no radial distortion (normalized mapping; exact identity only when source and destination dimensions match), 1 = radial correction |
| `0x28` | K1 | RW | 0 | signed Q16.16 radial coefficient (raw u32 written; interpreted `(int32_t)val / 65536.0`) |
| `0x2c` | K2 | RW | 0 | signed Q16.16 radial coefficient |
| `0x30` | START | WO | — | write triggers `run()` synchronously; not stored |
| `0x34` | STATUS | RO | 0 | bit 0 DONE, bit 1 ERROR; cleared at start of `run()` |
| `0x38` | IRQ_ENABLE | RW | 0 | mask bits 0..1 (`val & 3`) |
| `0x3c` | IRQ_STATUS | RO | 0 | latched bits 0..1 |
| `0x40` | IRQ_CLEAR | W1C | 0 | clears matching `IRQ_STATUS` bits (`val & 3`); reads 0 |
| other | reserved | — | 0 | read 0, writes ignored |

## Pixel format

- Only format 0 = RGB888: 3 bytes per pixel, byte order `[R, G, B]` at `x*3 + {0,1,2}`.
- `kMaxDim = 256` for all of `SRC_W`, `SRC_H`, `DEST_W`, `DEST_H`.

## Execution semantics (current synchronous implementation)

On `write_reg(0x30)`:

1. `status_ = 0`.
2. Validation failure if any:
   - `FORMAT != 0` or `MODE > 1`;
   - any of `SRC_W/SRC_H/DEST_W/DEST_H` is 0 or `> kMaxDim (256)`;
   - `SRC_STRIDE < SRC_W * 3` or `DEST_STRIDE < DEST_W * 3`;
   - `(uint64_t)SRC_ADDR + (uint64_t)SRC_STRIDE * SRC_H > 0x100000000ULL` or same for dest;
   - memory interface null.
3. On failure: `STATUS = 1 << 1` (error), `IRQ_STATUS |= 1 << 1`; no memory access.
4. Success path:
   - allocate source buffer `SRC_STRIDE * SRC_H` bytes and destination buffer `DEST_STRIDE * DEST_H` bytes
     zero-initialized;
   - read the whole source buffer via one `SecureMemory::read` (chunked 4096 by `RemoteMemory`);
   - for each destination pixel `(dx, dy)`:
     - `k1 = (double)(int32_t)K1 / 65536.0`, `k2 = (double)(int32_t)K2 / 65536.0`;
     - `cxs = SRC_W / 2.0`, `cys = SRC_H / 2.0`, `cxd = DEST_W / 2.0`, `cyd = DEST_H / 2.0`;
     - `nx = (dx + 0.5 - cxd) / cxd`, `ny = (dy + 0.5 - cyd) / cyd`;
     - `MODE == 0`: `scale = 1.0` (no radial distortion; normalized mapping. It is an exact identity only when
       `SRC_W == DEST_W`, `SRC_H == DEST_H`, and strides match; unequal dimensions perform a normalized resize);
     - `MODE == 1`: `r2 = nx*nx + ny*ny`, `scale = 1.0 + k1*r2 + k2*r2*r2`;
     - sample at `sx = nx * scale * cxs + cxs - 0.5`, `sy = ny * scale * cys + cys - 0.5`;
   - bilinear sampling with edge clamp:
     - clamp `sx` to `[0, SRC_W-1]`, `sy` to `[0, SRC_H-1]`;
     - `x0 = floor(sx)`, `y0 = floor(sy)`, clamped; `x1 = min(x0+1, SRC_W-1)`, `y1 = min(y0+1, SRC_H-1)`;
     - `wx = sx - x0`, `wy = sy - y0`;
     - per channel `c in 0..2`: `v = v00*(1-wx)*(1-wy) + v10*wx*(1-wy) + v01*(1-wx)*wy + v11*wx*wy`;
       `out[c] = clamp(lround(v), 0, 255)`;
   - write whole destination buffer (`DEST_STRIDE * DEST_H` bytes) via one `SecureMemory::write`;
     destination padding stays zero;
   - any read/write failure aborts with error status/IRQ;
   - on success: `STATUS = 1 << 0`, `IRQ_STATUS |= 1 << 0`.
5. `irq()` = `(IRQ_STATUS & IRQ_ENABLE) != 0`; level output wired to Remote-Port wire 7.

**IRQ latch retention:** starting a new job sets `STATUS = 0` but does **not** clear `IRQ_STATUS`. Latched
done/error bits remain until W1C (`0x40`) or reset; a later error may therefore coexist with an uncleared prior
DONE bit, and `irq()` remains the enabled OR of all latched bits.

## Reset

`reset()` clears SRC/DEST addresses, all four dimensions, strides, FORMAT, MODE, K1, K2, STATUS, IRQ_ENABLE,
IRQ_STATUS. No active-job state exists (synchronous).

## Known limitations (current implementation)

- Entire execution inline inside `write_reg(0x30)`; no BUSY state, async scheduling, timing or stages.
- Whole source and destination buffers allocated after validation with only an implied size bound from dims
  `<= 256` and stride `>= 3*w`; guest-controlled stride is not upper-bounded (allocation can exceed the
  minimal 256×256×3 frame size up to the 32-bit address limit). Any stride/frame-size limits introduced by the
  refactor are configurable simulation-model resource limits, not existing hardware ABI guarantees; document
  defaults, external error mapping, and compatibility impact.
- Coordinate generation, interpolation and memory movement are combined in one function.
