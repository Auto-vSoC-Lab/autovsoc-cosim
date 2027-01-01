# DSC / eDP / SLC register maps (Phase 8, hardware-local/test-only)

Test apertures `dsc_sc` (`0x22800000`), `edp_sc` (`0x22900000`),
`slc_sc` (`0x22a00000`) are unmapped; no QEMU-visible ABI.

- DSC: VERSION `0x00010000`; configure width/height (1..4096), bits/pixel
  1..16, packet-size abstraction (64-byte packet units), encode/decode
  pass-through functional output, explicit state/config/unsupported/input
  errors.
- eDP controller/PHY abstraction: link states OFF → DETECT → TRAINING →
  TRAINED/FAILED; 3 training steps; configure mode (width/height ≤4096,
  refresh 1..240 Hz); frame handoff only when TRAINED (explicit LINK_DOWN
  otherwise, frame bounds 4 MiB); link reset; reset.
- SLC: performance-only direct-mapped counters (lines, line bytes, hits,
  misses, writes, bytes served), invalidate/reset; not a coherent data cache,
  no hardware coherency claim.
