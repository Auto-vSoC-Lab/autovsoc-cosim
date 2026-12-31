# Timing, completion, IRQ and reset contract

Status: target contract (2026-12-31; derived from spec v0.1 + Opus review P0/P1 findings)
Applies to: ISP, LDC, SIP; common infrastructure in `include/common/`, `include/infrastructure/` (planned).
Related: `terminology.md`, `../register-maps/*.md`, `../ip-specs/*.md`.

## 1. Profiles

| Profile | Selection | Command/START write behavior | Completion |
|---|---|---|---|
| Functional (default) | no env / `AUTOVSOC_PROFILE=functional` | Returns only after completion is visible (see §2) | Zero modeled time |
| Timed (opt-in) | `AUTOVSOC_PROFILE=timed` | Returns with BUSY observable; no blocking computation in `b_transport` | Event-driven after modeled delays |

The default launch command `autovsoc-cosim <unix-socket>` and default profile must not change. All timing values are
simulation estimates / `TBD` configured in `SocConfig`; no silicon frequencies or cycle-accuracy claims.

## 2. Functional profile completion rule (normative)

The command/START MMIO write **must not return to the QEMU peer until**:

1. DONE or ERROR status is published;
2. result/status registers are readable with their final values;
3. successful output memory writes (if any) have been issued through the guest-memory path;
4. IRQ status bits and the IRQ output/wire state are updated.

The next MMIO transaction from QEMU (typically status/result/IRQ read) must observe completion without polling, extra
`sc_start()`, or added delay. Implement via the common job-executor fast path or a proven adapter-level delta-drain
mechanism — do not rely on an unspecified `SC_THREAD` delta notification. QEMU's existing qtests are the acceptance
test for this rule.

## 3. Timed profile behavior

- Command write latches an immutable job context, sets BUSY, notifies the worker, and returns.
- Worker waits modeled delays between stages (`T_job = T_setup + T_dma_read + T_processing + T_dma_write + T_completion`;
  `T_dma = T_fixed_overhead + bytes / bytes_per_sec`; `T_stage = T_stage_setup + work_units / work_units_per_sec`);
  round deterministically to simulator time resolution (ns).
- **Output commit ordering:** IPS/ LDC/SIP compute into local buffers, wait the modeled read/processing/DMA-write
  latency (checking generation after every wait), and only then commit output bytes to guest memory; completion
  latency is waited before publishing DONE/result/IRQ. Output is therefore not visible while the DMA-write phase
  is still pending. A reset during a modeled wait cancels the job before pending output is committed; rows/chunks
  already committed by earlier completed rows/chunks remain (no rollback implied).
- **Processing result vs execution:** processing latency is applied whenever processing actually executed,
  including ECDSA `VERIFY` failures (`VERIFY` is a completed cryptographic check, not skipped work). Valid and
  invalid ECDSA verifies have the same modeled timing and differ only in result/status.
- **Zero-byte DMA:** a transfer with zero bytes is not a DMA transaction; `dma_delay(0)` is zero (no fixed
  overhead or transfer term). Commands with no output DMA (ECDSA verify, LOAD_KEY) incur no DMA-write latency.
  LOAD_KEY's internal Key Vault write uses the separate `TimingParams::key_vault_write_ns` parameter (default 0,
  simulation estimate/TBD), not `dma_fixed_ns`.
- BUSY is observable externally/internally per IP definition (update status bit as defined; internal `IpJobState`).
- Completion publishes output/result/status first, then IRQ status, then invokes `on_irq_change`.
- A command while BUSY is rejected/ignored without mutating active job context/registers (trace `JobRejectedBusy`).

## 4. Delay ownership policy

Decide once per layer and keep consistent:
- TLM `b_transport` calls return/accumulate delay in the `sc_time& delay` argument (register access delay only in
  timed profile; zero in functional).
- IP computation/DMA timing is owned by the IP timing model and consumed by the worker with `wait(sc_time)` in
  timed profile; functional profile uses the job-executor fast path with zero modeled time.
- IPs construct `DmaChannel` without a `TimingParams` pointer so DMA delay is not computed twice; `DmaResult.delay`
  is only populated when a caller explicitly passes timing params (covered by `test_common`).

## 5. IRQ contract

- `irq = (irq_status & irq_enable) != 0`; output updates whenever status/enable changes.
- Completion and error are separate latched causes where the ABI has separate bits/wires; alert is separate for HSM.
- Enable masks delivery, not event recording.
- **IRQ latch retention:** START/COMMAND clears operation status/busy as currently defined but MUST NOT clear
  `IRQ_STATUS`. Only W1C (`0x34`/`0x40`/`0x34` for HSM) or reset clears it; a later error may coexist with an
  uncleared prior DONE bit. BootCtrl is the exception (`run()` clears `irq_status_` at start).
- Output/status must be visible before the IRQ assertion is observable.
- `on_irq_change` callbacks are bound to `AutoVSocCosimTop::update_irqs()` in each IP phase (before that phase's
  QEMU gate) so delayed completions/errors/resets update Remote-Port wires event-driven. Current top updates IRQs
  only after MMIO access or reset.

## 6. Reset contract

- Reset is distributed per Remote-Port device ID via `CtrlBridge` → `ResetController` (device IDs 1..6); polarity is
  active-high method/reset, no inverted `reset_n` without adapter.
- Reset clears volatile registers, status and pending IRQ state; zeroizes Key Vault (HSM reset contract); cancels
  any in-flight job by bumping the generation counter so stale completions are discarded (no stale IRQ/output).
- Reset must not erase persistent QEMU-owned OTP/eFuse or SecDebug lifecycle state (SecDebug `reset()` is a no-op).
- BootCtrl reset clears config/result/digest/IRQ but not OTP (OTP owned by QEMU).

## 7. Clock domains

- Named configuration domains: `isp_clk`, `ldc_clk`, `sip_clk`, optional `soc_bus_clk`; shared default source allowed.
- `ClockDomainConfig` is **metadata only** in this milestone (no `sc_clock`/`sc_in<bool>` ports, no clock gating,
  no cycle-based sequencing). Periods are `TBD` simulation estimates; do not hardcode silicon rates and do not
  describe the model as cycle-accurate.
- Timed profile derives per-IP delays from configured timing parameters; functional profile ignores modeled delays.
- A future clocked-hardware milestone would connect IPs to real clock/reset ports through a common interface; the
  current behavioral/timing model remains independent of that layer.

## 8. Resource limits

- Bounds (ISP max dim/stride/frame bytes/max pixels, LDC max dim/stride/frame bytes, SIP max buffer) are
  configurable simulation-model resource limits; rejects map to existing error bits/result codes.
- Guest-controlled sizes and products (`w*bpp`, `stride*h`, `w*h`) are validated in 64-bit before allocation;
  failure after partial output writes leaves already-written bytes but never reports success (no rollback).
- Environment values are validated (strict unsigned parse; negative/trailing garbage rejected) and clamped to
  hard maxima in `SocConfig` (`kHardMax*`): dim ≤ 4096, stride ≤ 1 MiB, frame ≤ 16 MiB, pixels ≤ 1 Mi pixels,
  SIP buffer ≤ 64 KiB, DMA chunk ≤ 64 KiB. `AUTOVSOC_TRACE` is parsed as a boolean (`0/false/off/no` = off).
- `DmaChannel` chunk size is injected into each IP via `set_dma_chunk(SocConfig::dma_chunk)`.

## 9. Implemented status (2026-12-31)

- ISP/LDC/SIP are async worker subsystems with BUSY, timed waits, generation-safe reset cancellation and
  event-driven `on_irq_change`; functional profile completes visibly before the MMIO write returns.
- `RegTlmBridge` validates payload/command/byte-enables/streaming-width/range, uses explicit little-endian
  access and adds optional `reg_access_ns` delay; `RemoteMemory` rejects null/out-of-range transfers and
  discards per-chunk TLM delay (documented limitation; `SecureMemory` bool cannot report partial bytes).
- HSM AES-CTR validates source/IV/destination in 64-bit; Key Vault uses `OPENSSL_cleanse`; BootCtrl/RemoteOtp
  propagates OTP failures to `BAD_ARG` and clears the digest at START.
- `hmac_boot()` returns false while SIP is Busy/Accepted or in Reset; otherwise synchronous read-only Key Vault
  access (documented and tested).
