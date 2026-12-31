# Golden vectors (Phase 0 baseline)

Captured on 2026-12-31 with the pre-refactor `IspModule` and `LdcModule` (`autovsoc-cosim` @ `6c9adb3`)
using `SimpleMemory(base = 0x80000000, size = 0x400000)`, `src_addr = 0x80001000`, `dst_addr = 0x80002000`.
Generator source: `D:\Auto-vSoC-Lab\plans\tools\gen_phase0_vectors.cpp` (kept outside this repo).

These outputs are the compatibility contract for the Phase 2/3 refactor. Do not regenerate them from the new
implementation; tests must compare new outputs against these files.

## Vector descriptions

### `isp_passthrough_src.bin` / `isp_passthrough_dst.bin` (32 bytes each)

- Operation: ISP same-format pass-through, format 0 (RGB888) → 0 (RGB888).
- Geometry: `w = 4`, `h = 2`, `src_stride = 16`, `dst_stride = 16` (visible 12 bytes + 4 padding bytes/row).
- Source: RGB bytes `[R, G, B]` at `x*3 + {0,1,2}` with `R = 10 + x + 16*y`, `G = 40 + x + 16*y`,
  `B = 80 + x + 16*y`; row padding filled `0xaa`.
- Destination memory was pre-filled with `0xee` before the run; expected output has visible bytes copied
  and the 4 destination padding bytes per row equal to `0x00`.

### `isp_rgb2argb_src.bin` (60 B) / `isp_rgb2argb_dst.bin` (72 B)

- Operation: ISP format 0 (RGB888) → 1 (ARGB8888).
- Geometry: `w = 5`, `h = 3`, `src_stride = 20` (15 visible + 5 pad), `dst_stride = 24` (20 visible + 4 pad).
- Source: same RGB pattern as above; source padding `0xaa`.
- Destination: 4 bytes per pixel, little-endian 32-bit word `0xAARRGGBB` = bytes `[B, G, R, 0xff]`;
  destination row padding bytes are `0x00` (memory was pre-filled `0xee`).

### `ldc_identity_src.bin` / `ldc_identity_dst.bin` (192 B each)

- Operation: LDC mode 0 (identity), format 0 (RGB888).
- Geometry: `w = 8`, `h = 8`, `src_stride = dst_stride = 24`.
- Source visible pixels: `R = x*30 + y*3 + 5`, `G = x*7 + y*40 + 9`, `B = x*11 + y*13 + 21` (mod 256);
  padding bytes do not exist at stride 24 (8*3 = 24). Generator pre-fills unused bytes `0x55` (none here).
- Expected destination: pixel-exact copy of source (bilinear sampling lands exactly on integer coordinates).
- Verified SHA-256 of `ldc_identity_dst.bin` equals `ldc_identity_src.bin`.

### `ldc_radial_src.bin` / `ldc_radial_dst.bin` (192 B each)

- Operation: LDC mode 1 (radial), format 0 (RGB888).
- Geometry: `w = 8`, `h = 8`, `src_stride = dst_stride = 24`.
- Coefficients: `K1 = 0xffffe000` (`int32_t -8192` = Q16.16 `-0.125`), `K2 = 0`.
- Source: same pattern as identity (`ldc_radial_src.bin` is byte-identical to `ldc_identity_src.bin`).
- Expected destination: bilinear radial correction output with edge clamping as implemented by the baseline
  `LdcModule::sample()` (see `docs/register-maps/ldc.md`).

## Checksums (SHA-256)

```text
ca451c80a86a06fa35eba09e0ab03c31f28910524e41c3c411bdc52cd860a854  isp_passthrough_src.bin
00078f01f6a6771bad73a8ccf76363b07410a42b47ddbebae884f555912edcde  isp_passthrough_dst.bin
b0bb2af2d0b5220aa9747cbb0658f75640d7a440f217e2b15518cde358cc5538  isp_rgb2argb_src.bin
22d5eea21483367f9de840d45607bb4b9686074962e447f54358cc00ab536368  isp_rgb2argb_dst.bin
ff361040888dd5ed42f7502a08c086bd7caf54cb0888d6de41a21b23d6814ea4  ldc_identity_src.bin
ff361040888dd5ed42f7502a08c086bd7caf54cb0888d6de41a21b23d6814ea4  ldc_identity_dst.bin
ff361040888dd5ed42f7502a08c086bd7caf54cb0888d6de41a21b23d6814ea4  ldc_radial_src.bin
05a2c5c18389ea3e08da112a676cf6ee3f1575d1e86bfdaab58d15b7f7dfa159  ldc_radial_dst.bin
```
