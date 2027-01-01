# DPU register map (Phase 8, hardware-local/test-only)

QEMU remains owner of `autovsoc-dpu` at `0x23000000`; SystemC DPU is not
guest-visible; test aperture `dpu_sc` (`0x22600000`) is unmapped. Model API:
output config (width/height 1..1280x720, stride, XRGB8888 output), two planes
(enable, addr IOVA, width/height/stride, format 0 RGB888 / 1 XRGB8888,
opacity 0..255), nearest-neighbor scaling, two-plane alpha composition,
background color, output DMA address and optional sink callback. Events:
underflow on source DMA failure, overflow on frame/stride limit, explicit
unsupported format for NV12/YUV420/others; IRQ done/error W1C; reset clears
configuration/events/status. DMA via fabric master 6 (StreamID default 0x040).
