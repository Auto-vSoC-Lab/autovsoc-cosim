# Phase 2 — ISP hardware IP refactor

Status: implemented (2026-12-31; `test_isp` passes, QEMU `video-systemc`/`isp`/`all-systemc` pass)
Depends on: Phase 1 common infrastructure; Phase 0 golden vectors.

## Goal

Turn `IspModule` from an inline synchronous header into an independent SystemC hardware subsystem: register bank, job
controller with async worker and generation counter, row-streaming input/processing/output stages, DMA channel, timing
profile and IRQ controller. Preserve device ID 5, window `0x2210_0000`/`0x1000`, IRQ wire 6, register map and pixel behaviour.

## Files

```text
include/ips/isp/isp_registers.h
include/ips/isp/isp_stage.h
include/ips/isp/isp_pipeline.h
include/ips/isp/isp_ip.h
src/ips/isp/isp_registers.cpp
src/ips/isp/isp_pipeline.cpp
src/ips/isp/isp_ip.cpp
include/isp_module.h          # thin compatibility wrapper including ips/isp/isp_ip.h
tests/isp/test_isp.cpp        # build/test_isp
tests/vectors/isp_*.bin       # Phase 0 golden data
```

Keep class name `IspModule` (alias `IspIp` allowed) so `cosim_top.cpp`, `bridge_tlm.h` and existing tests compile unchanged.

## Register bank (`IspRegisterBank`)

Preserve existing offsets/policies exactly (from `include/isp_module.h`):

| Offset | Name | Access | Behaviour |
|---:|---|---|---|
| `0x00` | SRC_ADDR | RW | source frame base |
| `0x04` | DEST_ADDR | RW | destination frame base |
| `0x08` | SRC_W | RW | width (1..`max_dim`, default 256) |
| `0x0c` | SRC_H | RW | height (1..`max_dim`) |
| `0x10` | SRC_STRIDE | RW | bytes per source row, `>= w * bpp_in`, bounded by config max stride |
| `0x14` | DEST_STRIDE | RW | bytes per dest row, `>= w * bpp_out`, bounded by config max stride |
| `0x18` | SRC_FORMAT | RW | 0 = RGB888 (3 B/px), 1 = ARGB8888 (4 B/px) |
| `0x1c` | DEST_FORMAT | RW | 0 or 1 |
| `0x20` | CONFIG | RW | must be non-zero to start (existing behaviour) |
| `0x24` | START | WO | write triggers job acceptance; no stored value |
| `0x28` | STATUS | RO | bit 0 DONE, bit 1 ERROR; cleared to 0 when a new job starts |
| `0x2c` | IRQ_ENABLE | RW | bits 0..1 mask (done, error) |
| `0x30` | IRQ_STATUS | RO | bits 0..1 latched (done, error) |
| `0x34` | IRQ_CLEAR | W1C | write 1 clears matching irq_status bit |
| other | reserved | — | read 0, writes ignored |

- Descriptor table (`RegisterDesc`) used for reset values/policies and docs/tests.
- Reset clears all registers and latched status/irq.

## Internal components

### `IspJobController`

- State `IpJobState` + monotonic generation counter.
- On START (write `0x24`):
  - if `Busy`: reject silently (trace `JobRejectedBusy`); must not mutate the active job's latched context, registers or status;
  - otherwise latch immutable `IspJobContext { src_addr, dest_addr, w, h, src_stride, dest_stride, src_format, dest_format, config, generation }`;
  - set `state = Accepted`, `status = 0` (operation status only; latched `IRQ_STATUS` MUST NOT be cleared — only W1C `0x34` or reset clears it; a prior DONE bit may coexist with a later ERROR), transition to `Busy` and notify worker event.
- Completion (worker): publish memory output first, then `status = 1 << done` (or `1 << err`), latch `irq_status`, set `state = Done/Error`, invoke `on_irq_change` callback.
- W1C (`0x34`) clearing an IRQ status bit updates IRQ level and callback; internal state returns to Idle when cleared, while register-visible `STATUS` stays done/err until next START or reset exactly as current code. IRQ status is latched across new jobs; only W1C or reset clears it.
- Reset: bump generation, state `Reset` → `Idle`, clear registers/status/irq, callback; stale worker results discarded.

### `IspInputStage`

- Validates configuration before any allocation (all checks using 64-bit arithmetic):
  - `mem != nullptr`, `config != 0`;
  - `src_format <= 1`, `dest_format <= 1`, formats equal or `(0 → 1)` conversion only;
  - `w != 0 && h != 0 && w <= max_dim && h <= max_dim` (`max_dim` default 256);
  - `src_stride >= w * bpp_in`, `dest_stride >= w * bpp_out`;
  - stride bounds (`<= max_stride`, configurable default e.g. 1024) to prevent unbounded row allocations;
  - `(uint64_t)src_addr + (uint64_t)src_stride * h <= 0x100000000ULL` and same for dest.
- `max_dim`, `max_stride`, and row-buffer sizes are configurable simulation-model resource limits, not existing hardware ABI guarantees; document defaults, map rejects to the existing ERROR status bit, and keep all qtest configurations accepted. DMA failure after earlier rows may leave already-written guest bytes; the IP reports ERROR and never DONE/success (no rollback implied).
- Reads each source row via `DmaChannel` (chunked 4096 default) from `src_addr + y * src_stride`, length `w * bpp_in` (visible pixels only — matches current code which does not read padding).
- Failure mapping: invalid config → error status/IRQ; DMA read error → abort job with error status/IRQ, no output write.

### `IspProcessingPipeline` / `IspStage`

- `struct IspRowView { uint8_t* data; uint32_t width; uint32_t stride; uint32_t format; };`
- `struct StageResult { bool ok; uint32_t error; };`
- `class IspStage { virtual StageResult process(const IspRowView& in, IspRowView& out, const IspStageConfig&) = 0; }`
- Stages:
  - `PassThroughStage`: copies `width * 3` (RGB888) or `width * 4` (ARGB8888) bytes when formats match. Output row buffer is zero-filled before processing so destination padding bytes are deterministically zero.
  - `Rgb888ToArgb8888Stage`: exact existing byte mapping — for each pixel `x`: `out[4x+0]=in[3x+2]`, `out[4x+1]=in[3x+1]`, `out[4x+2]=in[3x+0]`, `out[4x+3]=0xff` (ARGB8888 little-endian word).
- Pipeline built per job from source/dest format; stages are independently testable; stage failure propagates to controller.
- Reuse row buffers (bounded `max_dim * 4` bytes each), no per-stage full-frame allocation.

### `IspOutputStage`

- Zero-fills destination row buffer (`dest_stride` bytes), applies pipeline output into visible pixels, writes full `dest_stride` row via `DmaChannel` to `dest_addr + y * dest_stride` (matches existing vector write with zeroed padding).
- Write failure aborts job with error status/IRQ; no partial frame reported as success.

### `IspDmaEngine`

- Integration of common `DmaChannel` around the injected `SecureMemory*` (top passes `isp_mem` → QEMU master 2).
- Tracks transferred bytes for timing/trace.

### `IspTimingModel`

- Uses `TimingParams` and formula from spec §7.3:
  `T_job = T_setup + T_dma_read + T_processing + T_dma_write + T_completion`;
  DMA per bytes; processing per work units (`w * h` or rows — document choice); deterministic rounding to ns.
- Functional profile (normative): the START write must return only after DONE/ERROR, result/status, successful output memory writes, and IRQ state are visible to the next MMIO transaction; implement via the common job-executor fast path or a proven adapter delta-drain mechanism, not an unspecified delta-cycle notification.
- Timed profile: command write returns with BUSY observable; worker completion is event-driven and delayed by modeled waits between input/pipeline/output stages; IRQ after final output published.
- Exposes `last_job_time()` for tests/trace.

### `IspInterruptController` / `irq()`

- Uses common `IrqController` (done bit 0, error bit 1).
- `irq()` returns `(irq_status & irq_enable) != 0`; top wires it to Remote-Port wire 6.

### `IspModule` (`IspIp`)

- `SC_HAS_PROCESS` with `SC_THREAD(job_worker)`; command event notified from register write; worker loops waiting on event, snapshots context, executes input → pipeline → output via `DmaChannel`, checks generation after every |wait| before publishing; calls `on_irq_change`.
- Public API preserved: `read_reg(uint32_t)`, `write_reg(uint32_t, uint32_t)`, `reset()`, `irq()`, plus `state()`, `last_error()`, `last_job_time()` for tests/trace.
- Constructor: `IspModule(sc_module_name, SecureMemory*, const IspTimingParams* = nullptr, TraceSink* = nullptr)` — default params = functional/zero; `on_irq_change` callback setter/hook for completion/error/W1C/reset.
- Register-write path never blocks on long computation (spec §5.5): `write_reg(0x24)` validates/latches/schedules; in functional profile the common job-executor fast path guarantees completion visibility before the write returns (D1), in timed profile it returns with BUSY observable.
- Phase 2 wires `IspModule::on_irq_change` to `AutoVSocCosimTop::update_irqs()` (wire 6) so timed completion/error/reset asserts/deasserts the IRQ event-driven; Phase 5 only verifies/document the wiring.

## Tests (`tests/isp/test_isp.cpp`)

- Same-format RGB888 pass-through golden (matches `tests/vectors/isp_passthrough*`), first/last pixel checks.
- Same-format ARGB8888 pass-through.
- RGB888→ARGB8888 golden (distinct R/G/B values, stride padding, alpha 0xff, odd dimensions).
- Stride/padding cases: destination padding bytes are zero; source padding ignored.
- Invalid configs: unsupported format (2), format mismatch (`1 → 0`), zero/257 dimensions, stride too small, stride above configured max, address overflow beyond `2^32`, `config == 0`, missing memory interface.
- DMA read failure and DMA write failure (mock memory failing specific address ranges): error status bit, error IRQ, no DONE bit, output not trusted.
- START while BUSY (timed profile/long job): second start ignored/trace `JobRejectedBusy`, active context not mutated, original result correct.
- Status/IRQ: IRQ enable mask, latched status, W1C clear, level formula, callback invocation.
- IRQ latch retention: a new START sets STATUS=0 but leaves prior IRQ_STATUS bits set; prior DONE coexists with later ERROR until W1C; reset clears.
- Timed profile: state BUSY observable before completion, `status == 0`, IRQ low; completion time equals expected modeled time; output bytes visible before IRQ assertion; callback updates IRQ event-driven.
- Reset during active job: no stale completion/IRQ; state/reset regs cleared; partial output not marked DONE.
- Functional profile default: immediate read-after-write check — after START write returns, the next MMIO read observes DONE/result/IRQ (no polling, no extra `sc_start()` in QEMU integration).
- Model resource limits: stride/frame-size rejects map to ERROR status and keep qtest configurations valid.
- Trace: events emitted only when enabled; no pixel payload dump.

## Verification / gate

- Build: `make -C /mnt/d/Auto-vSoC-Lab/autovsoc-cosim BUILD=/home/duoq/autovsoc-cosim-repo-build -j4`.
- Run `build/test_isp` (pass all).
- QEMU qtest with fresh binary and `AUTOVSOC_SC_BIN`: `/aarch64/autovsoc-v1/video-systemc`, `/aarch64/autovsoc-v1/isp` (and `all-systemc`) pass with default functional profile; add/verify an immediate read-after-write QEMU check (START followed directly by STATUS/IRQ read) before the gate.
- Existing `build/test_secure` still passes.
