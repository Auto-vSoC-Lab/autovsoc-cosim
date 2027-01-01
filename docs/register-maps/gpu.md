# GPU register map (Phase 8, hardware-local/test-only)

Not a QEMU-visible ABI; test aperture `gpu_sc` (`0x22500000`) is unmapped.
Functional command engine (`GpuIp`): Copy, Fill, Blit, Compose (XRGB8888
little-endian bytes B,G,R,X; RGB888 bytes R,G,B). Queue depth default 4,
bounded max dimension 4096 / frame 4 MiB, DMA via shared fabric master 5
(StreamID default 0x030). Explicit errors: unsupported op/format, bad config,
queue full, DMA error, overflow; status/IRQ done/error with W1C and reset
cancellation of queued commands. Register packaging follows the same
VERSION/CTRL/STATUS/IRQ pattern as `npu.md`; command descriptor fields:
opcode, format, src/dest/aux IOVA pairs, width/height, src/dest stride, color,
alpha, token.
