# Camera/CSI subsystem (Phase 6)

Status: reduced SystemC test-only/hardware-local model implemented (2027-01-01).
Owner gate: QEMU remains owner of `autovsoc-csi` at `0x2200_0000`; the SystemC camera
models are not mapped into the QEMU machine and are not guest-visible. A future
guest-visible integration requires the coordinated QEMU CSI owner migration + qtest.

## Scope implemented

- `include/memory/video_sram.h` / `src/memory/video_sram.cpp`: bounded 1 MiB default
  video SRAM pool, 4 KiB aligned buffers, deterministic buffer IDs, capacity/max-buffer
  checks, explicit errors, read/write only inside allocated buffers, reset/reuse.
- `include/ips/video/i2c_camera.h`: reduced I2C sensor register model (chip ID, mode,
  width/height, stream, seed), NACK for wrong address/invalid/unsupported values,
  deterministic synthetic frame generator for RGB888 and RAW12 (packed 12-bit
  little-endian bitstream; row bytes = ceil(width*12/8)).
- `include/ips/video/deserializer.h`: link abstraction (`Unlinked/Locked/LinkLost`),
  up to 4 inputs (2 default), lock/link-loss/reinit, frame payload validation.
- `include/ips/video/csi_rx.h`: packet/frame assembly for two virtual channels (up to
  4 configured), data types RGB888 (0) and RAW12 (1); RAW12→RGB888 scalar conversion
  (`R=G=B=sample[11:4]`); destination DMA/stride through `SecureMemory`; status,
  frame/line counters, packet-error/overflow counters, IRQ status/enable/W1C,
  explicit errors (`Disabled`, `BadVc`, `UnsupportedFormat`, `UnexpectedPacket`,
  `LineOverflow`, `PayloadLength`, `TargetError`, `FrameIncomplete`, `LinkLost`),
  link-loss event and reset.
- `include/ips/video/camera_ctrl.h`: driver-style camera controller register bank
  (VERSION 0x00010000, CTRL enable/start/release/reset/link-reinit, input, width,
  height, format, frame ID, seed, VC, IRQ enable/status/W1C, status/error, buffer
  address/ID/size, frames-done, link-state). Capture allocates a video SRAM buffer,
  configures sensor over I2C, locks/revalidates deserializer, drives CSI-RX
  registers with generated packets, latches done/error/overflow/link IRQ, and never
  silently overwrites a buffer (explicit capacity error on exhaustion).

## Register map (hardware-local/test-only, not a QEMU ABI)

CSI-RX: `0x00 VERSION`, `0x04 CTRL.ENABLE`, `0x08 VC_CFG` (bits1:0 vc,
bits3:2 count-1), `0x0c DATA_TYPE`, `0x10 WIDTH`, `0x14 HEIGHT`, `0x18 STRIDE`,
`0x1c DEST_ADDR`, `0x20 IRQ_ENABLE` (done/error/overflow/link), `0x24 IRQ_STATUS`,
`0x28 IRQ_CLEAR`, `0x2c STATUS` (busy/done/error/link), `0x30 FRAME_ID`,
`0x34 LINE_COUNT`, `0x38 ERROR_CODE`, `0x3c PACKET_ERR_COUNT`,
`0x40 OVERFLOW_COUNT`, `0x44 FRAMES_DONE`.

Camera controller: `0x00 VERSION`, `0x04 CTRL` (bit0 enable, bit1 start, bit2
release buffer, bit3 reset, bit4 link reinit), `0x08 INPUT`, `0x0c WIDTH`,
`0x10 HEIGHT`, `0x14 FORMAT`, `0x18 FRAME_ID`, `0x1c SEED`, `0x20 VC`,
`0x24 IRQ_ENABLE`, `0x28 IRQ_STATUS`, `0x2c IRQ_CLEAR`, `0x30 STATUS`,
`0x34 ERROR_CODE`, `0x38 BUFFER_ADDR`, `0x3c BUFFER_ID`, `0x40 FRAMES_DONE`,
`0x44 BUFFER_SIZE`, `0x48 LINK_STATE`.

## Tests

`tests/video/test_camera_pipeline.cpp` (`build/test_camera_pipeline`): video SRAM
capacity/overflow/ownership/reset; I2C NACK/unsupported format/RAW12 pack-unpack;
deserializer link-loss/reinit; CSI packet assembly, two-VC buffer isolation,
RAW12→RGB888 conversion, error/overflow/target/link-loss paths, IRQ/W1C; camera
controller driver-style capture, deterministic buffer/frame IDs, capacity error,
link loss/reinit, reset; camera→ISP→LDC golden output (RGB888 pass-through + LDC
identity) via register-style programming, no direct C++ frame injection.

## Limits / unsupported

- No QEMU-visible camera aperture/proxy/IRQ until coordinated QEMU CSI owner
  migration; no sensor/deserializer analog/PHY fidelity; no file replay source
  (synthetic deterministic generator implemented).
- No BLS/DPC/LSC/demosaic/CCM/AE/AWB or full ISP; RAW12 is only a bounded scalar
  conversion to RGB888; YUV/other formats return explicit errors.
- Frames are limited by configured video SRAM/frame bounds; no unbounded allocation.
