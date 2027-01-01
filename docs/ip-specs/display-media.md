# Display/media subsystem specification (Phase 8, reduced)

Status: implemented/verified reduced models (2027-01-01), hardware-local/test-only.
See register maps `gpu.md`, `dpu.md`, `codec.md`, `dsc_edp.md`.

## Blocks

- GPU (`GpuIp`): Copy/Fill/Blit/Compose 2D command engine over shared fabric
  memory; queue depth, bounded frame/dims, explicit errors, IRQ/W1C, reset.
- DPU (`DpuIp`): one output, two planes, nearest-neighbor scaling, RGB888 and
  XRGB8888 input composition to XRGB8888 output, output sink callback,
  underflow/overflow events, explicit unsupported format errors. QEMU remains
  owner of the guest-visible `autovsoc-dpu` window; no duplicate owner.
- Video Codec (`CodecIp`): encode/decode pass-through queue only; no mandatory
  optional/software codec; unsupported formats explicit.
- DSC (`DscIp`): 64-byte packet-size abstraction and pass-through encode/decode
  with configured dimensions/bpp and explicit state errors.
- eDP (`EdpCtrl`): OFF/DETECT/TRAINING/TRAINED/FAILED link training state
  machine, mode configuration, frame handoff only when trained, link reset.
- SLC (`Slc`): performance-only direct-mapped cache counter model; invalidate/
  reset; no data storage/coherency claim.

## Tests

`tests/display/test_display.cpp` (`build/test_display`): GPU fill/copy/blit/
compose golden, queue full, invalid op/format/config, DMA error, IRQ/W1C,
reset; DPU two-plane RGB888/XRGB8888 composition/scaling/opacity, sink output,
unsupported format, underflow, overflow, reset; Codec pass-through queue/error/
IRQ/reset; DSC encode/decode packet-size/state errors; eDP transitions/mode/
frame handoff/reset; SLC hit/miss/write/invalidate/reset.

## Limits

- Reduced functional models only; no GPU/vendor ISA, no codec bitstream,
  no analog DisplayPort/PHY or DSC compression algorithm claim; no cycle-level
  performance model; NV12/YUV420 and other unimplemented formats return
  explicit `UNSUPPORTED`.
