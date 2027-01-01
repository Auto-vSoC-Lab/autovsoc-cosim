# NPU internal specification (Phase 8, reduced)

Status: implemented/verified reduced model (2027-01-01), hardware-local/test-only.
See `docs/register-maps/npu.md` for the test MMIO map and `21`/`16` plans for
owner/gating constraints.

## Scope

- One NPU, one scheduler/descriptor queue (default 4, explicit QueueFull),
  four abstract compute lanes marker, 1 MiB default local SRAM (`NpuSram`),
  max tensor buffer 8 MiB/command but command operands+output must fit local
  SRAM (explicit SramOverflow otherwise).
- INT8/INT16 operations: Copy, MatMul, Conv2d (stride 1, pad 1), Depthwise
  Conv2d (stride 1, pad 1), ReLU, MaxPool 2×2, element-wise Add.
- All host DMA uses the shared 9-stage `DmaFabric` (master logical ID 4,
  StreamID default 0x020); source/weights/aux read into bounded local SRAM,
  output written to SRAM then DMA-written; explicit DMA/MMU errors propagate.
- Status/error/IRQ/W1C, bytes/ops/commands counters, reset cancellation of
  queued commands, deterministic integer outputs, bounded dimensions/shapes.

## Tests

`tests/npu/test_npu.cpp` (`build/test_npu`): golden INT8/INT16 MatMul, Conv2d,
DepthwiseConv2d, ReLU, MaxPool2x2, Copy, Add; register-style descriptor run;
API Conv2d via fabric; queue-full; unsupported opcode/dtype/shape; SRAM
overflow; DMA fault; disabled; reset cancellation; SRAM bounds.

## Limits

- No vendor NPU ISA/performance claim; no quantization/calibration, no
  multi-command concurrency; abstract lanes not cycle-modeled; only the bounded
  reduced op set above.
