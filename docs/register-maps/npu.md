# NPU register map (Phase 8, hardware-local/test-only)

Not a QEMU-visible ABI; aperture `npu_sc` (`0x22400000`) is reserved test-only
and unmapped (`cpu_access=none`). QEMU has no NPU owner.

| Offset | Register | Semantics |
|---:|---|---|
| 0x00 | VERSION | `0x00010000` |
| 0x04 | CTRL | bit0 ENABLE; bit1 START (build descriptor from regs, enqueue, run); bit2 RESET |
| 0x08 | STATUS | bit0 BUSY, bit1 DONE, bit2 ERROR, bit3 QUEUE_FULL |
| 0x0c | IRQ_ENABLE | bit0 done, bit1 error |
| 0x10 | IRQ_STATUS | RO latched bits |
| 0x14 | IRQ_CLEAR | W1C bits |
| 0x18 | ERROR_CODE | 0 none,1 bad opcode,2 bad dtype,3 bad shape,4 bad buffer,5 SRAM overflow,6 DMA error,7 queue full,8 disabled,9 unsupported,10 reset cancelled |
| 0x1c | QUEUE_PENDING | queued commands |
| 0x20 | BYTES_READ | DMA read bytes (low32) |
| 0x24 | BYTES_WRITTEN | DMA write bytes (low32) |
| 0x28 | OPS_COUNT | executed commands (low32) |
| 0x2c | COMMANDS_DONE | completed commands (low32) |
| 0x40 | OPCODE | 0 Copy, 1 MatMul, 2 Conv2d, 3 DepthwiseConv2d, 4 ReLU, 5 MaxPool2x2, 6 Add |
| 0x44 | DTYPE | 0 INT8, 1 INT16 |
| 0x48/0x4c | SRC_LO/HI | 64-bit source IOVA |
| 0x50/0x54 | DEST_LO/HI | 64-bit destination IOVA |
| 0x58/0x5c | WEIGHTS_LO/HI | 64-bit weights IOVA |
| 0x60/0x64 | AUX_LO/HI | 64-bit auxiliary IOVA |
| 0x68..0x74 | M,N,K,H | MatMul M/N/K; image height H |
| 0x78..0x84 | W,C,OC,STRIDE | image width/channels/out channels; conv stride (only 1 supported), |
| 0x88 | PAD | conv padding (only 1 supported) |
| 0x8c | COUNT | element count for Copy/Relu/Add |
| 0x90 | STREAM_ID | DMA StreamID (default 0x020) |
| 0x94 | CONTEXT_ID | context ID |
| 0x98 | TOKEN | completion token |

Status/IRQ W1C, reset clears queue/SRAM/status/counters, disabled returns explicit
error, unsupported ops/dtypes/shapes never fake success.
