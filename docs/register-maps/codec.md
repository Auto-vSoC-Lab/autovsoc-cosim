# Video Codec register map (Phase 8, hardware-local/test-only)

Not QEMU-visible; test aperture `codec_sc` (`0x22700000`) unmapped.
Reduced codec command engine: encode/decode queue (depth 4 default), format 0
= pass-through only, frame size 1..4 MiB, bounded queue returns
`UNSUPPORTED_FORMAT`/`BAD_CONFIG`/`QUEUE_FULL`/`DMA` explicit errors, DMA via
shared fabric master 7 (StreamID default 0x050), done/error IRQ with W1C and
reset. No mandatory external/software codec backend; unsupported formats never
fake success.
