# ISP hardware IP specification

Status: implemented (2026-12-31; baseline captured in `../register-maps/isp.md`)
Date: 2026-12-31
Implementation files: `include/ips/isp/*`, `src/ips/isp/*`; compatibility wrapper `include/legacy/isp_module.h`
QEMU references: `tests/qtest/autovsoc-v1-test.c` (`isp`, `video-systemc`, `video-systemc-pipeline`)
Normative register map: `../register-maps/isp.md`
Related: `../architecture/timing-and-reset.md`, `../architecture/terminology.md`

## 1. Identity and compatibility

- Remote-Port device ID 5; MMIO base `0x2210_0000`, size `0x1000`; IRQ wire 6.
- Public class `IspModule` (alias `IspIp` allowed); reset domain device ID 5.
- Freeze: register offsets `0x00..0x34`, formats 0/1, status/IRQ bit meanings, conversion mapping, DMA master ID 2.

## 2. Scope and fidelity

- Current baseline: synchronous pass-through and RGB888→ARGB8888; `kMaxDim = 256`.
- Target: SystemC hardware subsystem with stages, async job worker, DMA channel, timing profile, IRQ controller;
  default Functional profile preserves immediate completion; Timed profile opt-in.
- Non-goals: new ISP features/registers (BLS/DPC/LSC/demosaic/gamma/statistics), sensor tuning, RTL/cycle accuracy.

## 3. External interfaces

- MMIO 32-bit aligned little-endian register target (see register map).
- DMA/guest-memory through `SecureMemory*` (top passes `isp_mem` → QEMU master 2 via `MasterSecureMemory`).
- IRQ output `irq()` level = `(irq_status & irq_enable) != 0`, wired to wire 6; `on_irq_change` callback to top.
- Reset via `reset()` from `ResetController`/CtrlBridge; clock/timing via `IspTimingParams`/`SocConfig` (estimates/TBD).

## 4. Register and command contract

- Normative ABI: `../register-maps/isp.md` (SRC/DEST addr, dims, strides, formats, CONFIG, START WO, STATUS RO,
  IRQ_ENABLE, IRQ_STATUS, IRQ_CLEAR W1C at `0x34`; reserved read 0/write ignore).
- Output publication order: complete guest-memory writes → set STATUS DONE → latch IRQ_STATUS DONE → invoke
  `on_irq_change` (error path analogous with ERROR bit).
- IRQ latch retention: START clears STATUS to 0 but MUST NOT clear IRQ_STATUS; only W1C (`0x34`) or reset clears;
  prior DONE may coexist with a later ERROR.

## 5. State machine and sequencing

- **Current baseline:** `run()` executes inline in `write_reg(0x24)`; no BUSY state.
- **Target:** `IpJobState` RESET/IDLE/ACCEPTED/BUSY/DONE/ERROR + generation counter + immutable `IspJobContext`
  (addresses, dims, strides, formats, config, generation). Non-START writes latch registers only.
- START while BUSY: reject/ignore without mutating active context/registers/status; trace `JobRejectedBusy`.
- Functional profile (normative): START write returns only after DONE/ERROR, STATUS, output memory writes, IRQ state
  are visible to the next MMIO transaction (common job-executor fast path or proven adapter delta-drain).
- Timed profile: START returns with internal BUSY observable; worker waits modeled delays; completion event-driven.
- Reset: bump generation, cancel active job, clear regs/status/IRQ, state Reset→Idle, invoke callback; stale
  worker results discarded; no stale IRQ.

## 6. Internal architecture and data path

Target components: `IspRegisterBank`; `IspJobController`; `IspInputStage`; `IspProcessingPipeline` (`PassThroughStage`,
`Rgb888ToArgb8888Stage`, `IspStage` interface); `IspOutputStage`; `IspDmaEngine`/common `DmaChannel`;
`IspTimingModel`; `IspInterruptController` (common `IrqController`, bits done 0/error 1).

## 7. Functional semantics

- Format 0 RGB888: 3 bytes `[R,G,B]`; format 1 ARGB8888: little-endian 32-bit word `0xAARRGGBB` = bytes `[B,G,R,0xFF]`.
- Supported pairs: same-format 0→0 / 1→1 pass-through; conversion 0→1 only.
- Current conversion mapping: `out[4x+0]=in[3x+2]`, `out[4x+1]=in[3x+1]`, `out[4x+2]=in[3x+0]`, `out[4x+3]=0xff`.
- Per row: read `SRC_W * bpp_in` bytes from `SRC_ADDR + y*SRC_STRIDE` (padding ignored); destination row buffer
  zero-filled and written as full `DEST_STRIDE` bytes to `DEST_ADDR + y*DEST_STRIDE` (deterministic zero padding).
- Golden vectors: `tests/vectors/isp_passthrough_{src,dst}.bin`, `isp_rgb2argb_{src,dst}.bin` (4×2 stride 16;
  5×3 src_stride 20/dst_stride 24) — do not regenerate from new implementation.

## 8. Validation and error model

- Current baseline checks: `mem != null`, `CONFIG != 0`, formats ≤1, format pair allowed, dims 1..256, strides
  `>= w*bpp`, 64-bit address+stride*h ≤ `2^32`. Failure → STATUS ERROR bit + IRQ_STATUS error bit, no memory access.
- Target adds: `max_dim` (default 256), `max_stride` (model resource limit, proposed default 1024, configurable),
  overflow-safe 64-bit checks before allocation; rejects map to existing ERROR status bit (no new ABI bits);
  detailed causes via internal enum + trace only.
- DMA failure aborts job with ERROR; already-written guest bytes from earlier rows may remain, never report DONE.
- Busy START rejected without ABI change (trace only).

## 9. Timing and resource limits

- Formula: `T_job = T_setup + T_dma_read + T_processing + T_dma_write + T_completion`; DMA per bytes, processing per
  work units; deterministic ns rounding; values are simulation estimates/TBD.
- Model limits: dims ≤256 ABI-compatible baseline; stride bound is a simulation-model resource limit (default/impact
  tested; all qtest configs must pass). Row buffers bounded by max dims/stride. Functional: zero delays; Timed: waits.
- DMA chunk default 4096 bytes (common `DmaChannel`).

## 10. Reset, IRQ and security

- No sensitive data; key material not applicable. Trace must not dump pixel payloads by default.
- IRQ enable mask bits 0..1; W1C `0x34`; reset clears regs/status/IRQ; `on_irq_change` fires on completion, error,
  W1C and reset.

## 11. Verification and traceability

- Planned `tests/isp/test_isp.cpp` (`build/test_isp`): golden pass-through/RGB→ARGB, stride/padding, invalid
  format/dim/stride/overflow, DMA read/write failure, START while BUSY, IRQ mask/latch/W1C + latch retention,
  timed BUSY and completion time, reset during active job, immediate functional read-after-write, trace-off/on.
- QEMU gates: `/aarch64/autovsoc-v1/video-systemc`, `video-systemc-pipeline`, `isp`, `all-systemc` with fresh binary.
- Traceability: `../verification/requirements-to-tests.md`.

## 12. Limitations, TBDs and change history

- TBD: timed parameter defaults (simulation estimates); max_stride default confirmation; whether configurable max_dim
  later exceeds 256.
- Current baseline limitations: inline synchronous execution, guest-controlled stride allocation unbounded.
- Change history: 2026-12-31 created from spec v0.1 + Opus review amendments (IRQ latch retention, normative
  functional completion, model resource limits, mode-independent checks).
