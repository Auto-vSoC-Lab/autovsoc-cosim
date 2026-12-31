# ISP register map (baseline)

Source of truth: `include/isp_module.h`; QEMU end-to-end evidence: `tests/qtest/autovsoc-v1-test.c`
(`/aarch64/autovsoc-v1/isp`, `/aarch64/autovsoc-v1/video-systemc`).
Device ID 5, MMIO window `0x2210_0000` size `0x1000`, IRQ wire 6.

## Registers

| Offset | Name | Access | Reset | Meaning / side effects |
|---:|---|---|---:|---|
| `0x00` | SRC_ADDR | RW | 0 | source frame base (32-bit guest address) |
| `0x04` | DEST_ADDR | RW | 0 | destination frame base |
| `0x08` | SRC_W | RW | 0 | frame width, 1..`kMaxDim` (256) |
| `0x0c` | SRC_H | RW | 0 | frame height, 1..`kMaxDim` (256) |
| `0x10` | SRC_STRIDE | RW | 0 | bytes per source row, `>= SRC_W * bpp_in` |
| `0x14` | DEST_STRIDE | RW | 0 | bytes per dest row, `>= SRC_W * bpp_out` |
| `0x18` | SRC_FORMAT | RW | 0 | 0 = RGB888 (3 B/px), 1 = ARGB8888 (4 B/px) |
| `0x1c` | DEST_FORMAT | RW | 0 | 0 or 1 |
| `0x20` | CONFIG | RW | 0 | must be non-zero to start |
| `0x24` | START | WO | — | write triggers `run()` synchronously; not stored (reads 0) |
| `0x28` | STATUS | RO | 0 | bit 0 DONE, bit 1 ERROR; cleared to 0 at start of `run()`; stays until next run/reset |
| `0x2c` | IRQ_ENABLE | RW | 0 | mask bits 0..1 (`val & 3`) |
| `0x30` | IRQ_STATUS | RO | 0 | latched bits 0..1 (done, error) |
| `0x34` | IRQ_CLEAR | W1C | 0 | write 1 clears matching `IRQ_STATUS` bit (`val & 3`); reads 0 |
| other | reserved | — | 0 | read 0, writes ignored |

## Formats and pixel layout

- Format 0 RGB888: 3 bytes per pixel, byte order `[R, G, B]` at `x*3 + {0,1,2}`.
- Format 1 ARGB8888: 4 bytes per pixel, little-endian 32-bit word `0xAARRGGBB`
  (bytes `[B, G, R, 0xFF]` at `x*4 + {0,1,2,3}`).
- Supported operation pairs:
  - same format: format 0→0 or format 1→1 pass-through;
  - conversion: format 0 (RGB888) → format 1 (ARGB8888) only.
- Conversion mapping (existing code): `out[4x+0] = in[3x+2]`, `out[4x+1] = in[3x+1]`,
  `out[4x+2] = in[3x+0]`, `out[4x+3] = 0xff`.

## Execution semantics (current synchronous implementation)

On `write_reg(0x24)`:

1. `status_ = 0`.
2. Validation failure if any:
   - `SRC_FORMAT > 1` or `DEST_FORMAT > 1`;
   - `SRC_W == 0` or `SRC_H == 0` or either `> kMaxDim (256)`;
   - `SRC_STRIDE < SRC_W * bpp_in` or `DEST_STRIDE < SRC_W * bpp_out`;
   - `(uint64_t)SRC_ADDR + (uint64_t)SRC_STRIDE * SRC_H > 0x100000000ULL` or same for dest;
   - format mismatch not equal to `0 → 1`;
   - `CONFIG == 0` or memory interface null.
3. On validation failure: `STATUS = 1 << 1` (error), `IRQ_STATUS |= 1 << 1`; no memory access.
4. Success:
   - for each row `y` in `0..SRC_H-1`:
     - read `SRC_W * bpp_in` bytes from `SRC_ADDR + y * SRC_STRIDE` (row padding not read);
     - build a zero-filled output row of `DEST_STRIDE` bytes; copy/convert visible pixels;
     - write full `DEST_STRIDE` bytes to `DEST_ADDR + y * DEST_STRIDE` (dest padding is deterministic zero);
   - any DMA read/write failure aborts with error status/IRQ (same bits as validation failure);
   - on success: `STATUS = 1 << 0` (done), `IRQ_STATUS |= 1 << 0`.
5. `irq()` = `(IRQ_STATUS & IRQ_ENABLE) != 0`; level output wired to Remote-Port wire 6.

Note: `STATUS` is fully overwritten with a single bit (done or error); there is no BUSY bit exposed in the
register ABI. Row processing is per-row DMA (2 transactions per row), not per-pixel.

**IRQ latch retention:** starting a new job sets `STATUS = 0` but does **not** clear `IRQ_STATUS`. Latched
done/error bits remain until W1C (`0x34`) or reset; a later error may therefore coexist with an uncleared prior
DONE bit, and `irq()` remains the enabled OR of all latched bits.

## Reset

`reset()` clears SRC/DEST addresses, width/height, strides, formats, CONFIG, STATUS, IRQ_ENABLE, IRQ_STATUS.
No active-job state exists (synchronous).

## Known limitations (current implementation)

- Entire execution inline inside `write_reg(0x24)`; no BUSY state, no async job scheduling, no timing/profile.
- Allocations: output row vector sized `DEST_STRIDE` (guest-controlled; no upper bound beyond the 32-bit address
  check) — a huge stride can cause large allocation. Any stride/dimension limits introduced by the refactor are
  configurable simulation-model resource limits, not existing hardware ABI guarantees; document defaults, external
  error mapping, and compatibility impact.
- No separate stages/engines; pass-through and RGB888→ARGB8888 are branches in `run()`.
