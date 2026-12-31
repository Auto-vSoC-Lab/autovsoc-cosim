# Phase 1 — Common infrastructure and hardened bridge

Status: implemented (2026-12-31; `test_common` passes, existing tests pass, QEMU qtests pass)
Depends on: Phase 0 baseline and golden data.

## Goal

Introduce reusable common helpers (state, timing, registers, IRQ, DMA, master registry, trace, config, reset, device map)
and harden the QEMU/Remote-Port adapter without rewriting ISP/LDC/SIP algorithms yet. Existing behaviour and build must remain valid.

## New files

```text
include/common/ip_state.h
include/common/ip_timing.h
include/common/register_access.h
include/common/irq_controller.h
include/common/dma_channel.h
include/common/dma_master_registry.h
include/common/trace.h
include/infrastructure/soc_config.h
include/infrastructure/clock_domains.h
include/infrastructure/reset_controller.h
include/infrastructure/device_map.h
src/common/trace.cpp
src/infrastructure/soc_config.cpp
src/infrastructure/reset_controller.cpp
tests/common/test_common.cpp
```

## Component design

### `ip_state.h`

- `enum class IpJobState { Reset, Idle, Accepted, Busy, Done, Error };`
- Small generation helper (`IpGeneration { uint32_t gen = 0; uint32_t bump(); bool current(uint32_t) const; }`) for reset/cancel safety.

### `ip_timing.h`

- `enum class SimProfile { Functional, Timed };`
- `struct TimingParams { double setup_ns = 0; double dma_fixed_ns = 0; double dma_bytes_per_sec = 0; double process_work_units_per_sec = 0; double completion_ns = 0; double reg_access_ns = 0; };`
- Deterministic helpers: `sc_time dma_delay(uint64_t bytes, const TimingParams&)`, `sc_time stage_delay(double work_units, const TimingParams&)`, rounded to the simulator time resolution (ns).
- All defaults zero = functional profile; non-zero values only from timed configuration and documented as simulation estimates / `TBD`.

### `register_access.h`

- `enum class RegisterAccess { RO, WO, RW, W1C, Reserved };`
- `struct RegisterDesc { uint32_t offset; const char* name; uint32_t reset_value; RegisterAccess access; uint32_t writable_mask; bool side_effect; };`
- Helpers: descriptor lookup, masked write, W1C apply, reserved read/write policy (reserved reads 0, writes ignored unless documented otherwise). Optional read/write helpers used by IP register banks; no generated DSL.

### `irq_controller.h`

- `class IrqController { uint32_t status_ = 0, enable_ = 0; void latch(uint32_t bits); void clear_w1c(uint32_t bits); void set_enable(uint32_t mask); uint32_t status() const; uint32_t enable() const; bool irq() const { return (status_ & enable_) != 0; } void reset(); };`
- Level semantics: `irq = (status & enable) != 0`; status latches until W1C; enable masks delivery only.

### `dma_channel.h`

- `class DmaChannel` wrapping the existing `SecureMemory*` abstraction (`include/secure_mem.h`; implementation in top is `RemoteMemory`/`MasterSecureMemory`, tests use `SimpleMemory`).
- `enum class DmaError { Ok, NullBuffer, ZeroLength, RangeError, BusError, ConfigError };`
- `DmaResult { DmaError error; uint64_t bytes; sc_time delay; }`
- `read(uint32_t addr, void* buf, size_t len)` / `write(uint32_t addr, const void* buf, size_t len)`:
  - reject null buffer when `len > 0`;
  - zero length returns Ok without a transaction;
  - checked 64-bit range: `uint64_t(addr) + len <= 0x100000000ULL` (reject wrap/overflow);
  - split into chunks (default 4096, configurable via `SocConfig`), stop on first failed chunk and return `BusError`;
  - `bytes` counts only **fully completed chunks**: `SecureMemory::read/write()` return `bool` and cannot report partial bytes within the failing chunk — do not claim exact partial-byte accounting;
  - accumulate optional delay (from `TimingParams`);
  - no partial transfer reported as success; already-written guest bytes from earlier chunks may remain (no rollback implied).
- IP-specific buffer/dimension validation stays in the IP.

### `dma_master_registry.h`

- `struct DmaMasterConfig { const char* name; uint16_t qemu_master_id; const char* role; };`
- Registry entries preserved exactly: `system` → 0 (generic QEMU memory path), `isp` → 2 (DMA-fabric ISP master), `ldc` → 3 (DMA-fabric LDC master).
- Lookup by name; comment that `qemu_master_id` is not an Arm SMMU StreamID; no new masters added.

### `trace.h` / `src/common/trace.cpp`

- `enum class TraceEvent { MmioRead, MmioWrite, JobAccepted, JobRejectedBusy, DmaReadStart, DmaReadDone, DmaReadError, DmaWriteStart, DmaWriteDone, DmaWriteError, StageStart, StageDone, JobDone, JobError, IrqAssert, IrqDeassert, ResetAssert, ResetComplete };`
- `struct TraceRecord { TraceEvent event; const char* ip; uint32_t generation; uint32_t op; uint64_t addr; uint32_t bytes; uint32_t result; };`
- `TraceSink` disabled by default; enabled by non-empty `AUTOVSOC_TRACE` env var; prints `time_ns event ip=... gen=... op=... addr=... len=... result=...` to stderr. Never logs key bytes, plaintext, or payload dumps.
- Uses simulation time (`sc_time_stamp()`), never host wall clock.

### `soc_config.h` / `src/infrastructure/soc_config.cpp`

- `struct SocConfig { SimProfile profile = SimProfile::Functional; uint32_t dma_chunk = 4096; uint32_t isp_max_dim = 256; uint32_t isp_max_stride = 1024; uint32_t ldc_max_dim = 256; uint64_t ldc_max_frame_bytes = 1u << 20; uint32_t sip_max_buf = 4096; TimingParams isp, ldc, sip; bool trace_enabled = false; static SocConfig from_env(); };`
- `AUTOVSOC_PROFILE=timed` selects timed profile; default is `functional` so the existing QEMU qtest launch `autovsoc-cosim <socket>` and read-after-write expectations are unchanged.
- All timing values are simulation estimates / `TBD`; missing values must be clearly labelled, never implied silicon rates.
- `isp_max_stride`, `ldc_max_frame_bytes`, `isp_max_dim`, `ldc_max_dim`, `sip_max_buf` are configurable simulation-model resource limits, not existing hardware ABI guarantees. Document defaults, external error mapping, and compatibility impact; all existing QEMU qtest configurations must remain accepted.

### `clock_domains.h`

- `struct ClockDomainConfig { const char* name; double period_ns; bool simulation_estimate; };` named `isp_clk`, `ldc_clk`, `sip_clk`, `soc_bus_clk`.
- Shared default source allowed; IPs receive their timing/clock configuration (no hardcoded silicon frequencies; period `TBD` in docs).

### `reset_controller.h` / `src/infrastructure/reset_controller.cpp`

- `ResetController` maps QEMU module device ids 1..6 to registered reset callbacks; `reset_module(id)` calls the IP `reset()`, then a common `on_reset(id)` hook so the top can refresh IRQ wires.
- Polarity: active-high reset method (matches current QEMU `RP_DEV_CTRL` writes); no inverted `reset_n` without an adapter.

### `device_map.h`

- Static table of `{ device_id, name, rp_dev, mmio_base, mmio_size }` for HSM/TRNG/SecDebug/BootCtrl/ISP/LDC (values from spec §1.1). Used by `cosim_top.cpp` and tests instead of scattered literals.

## Bridge hardening (`src/bridge_tlm.h`, preserved as the adapter header for this phase)

**Status (2026-12-31):** initial hardening is already implemented in `src/bridge_tlm.h` — `RegTlmBridge` command/
null/length/byte-enable/streaming-width/alignment/range checks with TLM error responses; `CtrlBridge` metadata and
range checks; `RemoteMemory` zero-length/null/`2^32` range checks. Bridge checks were added to
`tests/test_secure.cpp`. Phase 1 still owns: explicit little-endian load/store, configurable `register_access_delay`,
the reusable `DmaChannel` wrapper (with chunk accounting/timing/trace), and the full `build/test_common` binary.

### `RegTlmBridge`

Validate before touching payload/register model; set proper TLM response status (never `TLM_OK_RESPONSE` on invalid input):

- null register model;
- `data_ptr == nullptr`;
- `data_length != 4`;
- streaming width incompatible with 4-byte access (require `streaming_width == data_length` or accepted 4-byte equivalent per TLM convention; reject anything else);
- byte-enable transaction (`byte_enable_ptr != nullptr || byte_enable_length != 0`) rejected with `TLM_BYTE_ENABLE_ERROR_RESPONSE`;
- command must be exactly `TLM_READ_COMMAND` or `TLM_WRITE_COMMAND` (otherwise `TLM_COMMAND_ERROR_RESPONSE`);
- address aligned to 4 bytes;
- range check without overflow: `addr >= base && (addr - base) <= (size - 4)` (64-bit, handles `addr` near `UINT64_MAX` and `base+size` overflow);
- reserved offsets follow register model policy (`read_reg` returns 0, writes ignored) documented in register maps;
- `delay += register_access_delay` (functional zero; timed configurable via `TimingParams::reg_access_ns`) — never discard caller's incoming delay;
- explicit little-endian load/store for the 4-byte register value (ABI is little-endian; do not rely on host-endian `memcpy` silently, or explicitly test/document the little-endian host assumption);
- `on_access` callback unchanged (used by top to refresh IRQ wires on MMIO access).

### `RemoteMemory` hardening

- `xfer()` validates null `buf` when `len > 0`, handles zero length explicitly, rejects `(uint64_t)addr + len > 0x100000000ULL`, keeps 4096-byte chunking default, stops immediately on failed chunk and returns false. **Implemented 2026-12-31**; per-chunk TLM delay is still discarded (documented limitation).
- `MasterSecureMemory`/`RemoteOtp` behaviour and master IDs unchanged (`read_as`/`write_as` keep `genattr_extension::set_master_id`).
- No byte enables/extra attributes added to the transport.

### `CtrlBridge`

- Keep write-only 4-byte check and address range 1..255; null callback guard; routes to `ResetController` in top (Phase 5).

## Tests (`tests/common/test_common.cpp`, built as `build/test_common`)

Phase 1 gate tests required by spec:

- invalid TLM command (`TLM_IGNORE_COMMAND`) → `TLM_COMMAND_ERROR_RESPONSE`;
- null `data_ptr`;
- wrong `data_length` (2, 8);
- unaligned MMIO address;
- out-of-range MMIO address (below base, at base+size, near `UINT64_MAX` overflow);
- byte-enable transaction rejected;
- streaming-width mismatch rejected;
- reserved offset read/write policy via a mock register model;
- delay accumulation (incoming delay preserved/added);
- DMA null buffer, zero length, range overflow, chunk boundary (mock memory counts transactions: 4096 chunks), mid-transfer error propagation and byte accounting;
- IRQ mask/W1C/level/reset behavior;
- reset bumps generation and a stale job generation is rejected;
- `DmaMasterRegistry` returns 0/2/3 for `system`/`isp`/`ldc`;
- trace disabled by default and no sensitive payload emitted;
- explicit little-endian register encode/decode test (value `0x11223344` → bytes `44 33 22 11`);
- `DmaResult.bytes` counts completed chunks only after a mid-transfer chunk failure.

## Build changes

- Update `Makefile` object lists for new `src/common`, `src/infrastructure` sources.
- Add `build/test_common` target and include it in `make test` (keeping `build/test_secure`).
- README `LDFLAGS` override claim already corrected to list `CXXFLAGS`/`LDLIBS`; optionally add `$(LDFLAGS)` to link recipes if linker-flag override support is desired.
- Do not change `build/autovsoc-cosim` name or launch command.

## Gate

`make` builds; `build/test_common` passes; existing `build/test_secure` still passes; QEMU SystemC smoke qtests still pass with default functional profile.
