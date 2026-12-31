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
- BUSY is observable externally/internally per IP definition (update status bit as defined; internal `IpJobState`).
- Completion publishes output/result/status first, then IRQ status, then invokes `on_irq_change`.
- A command while BUSY is rejected/ignored without mutating active job context/registers (trace `JobRejectedBusy`).

## 4. Delay ownership policy

Decide once per layer and keep consistent:
- TLM `b_transport` calls return/accumulate delay in the `sc_time& delay` argument (register access delay only in
  timed profile; zero in functional).
- IP computation/DMA timing is consumed by the worker with `wait(sc_time)` in timed profile; functional profile uses
  the job-executor fast path with zero modeled time.
- Do not double count: DMA delay is modeled once (channel/timing model), not both in the TLM delay and worker wait.
- Do not use host wall clock for simulation assertions; assert `sc_time_stamp()`.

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
- Periods are `TBD` simulation estimates in `SocConfig`; do not hardcode silicon rates.
- Timed profile derives per-IP delays from configured timing parameters; functional profile ignores modeled delays.

## 8. Resource limits

- New bounds (e.g. ISP max stride, LDC max frame bytes, SIP max buffer) are configurable simulation-model resource
  limits; document default, external error mapping (existing error bits/result codes), compatibility impact, and
  keep all existing QEMU qtest configurations accepted.
- Guest-controlled sizes are validated (64-bit arithmetic) before allocation; failure after partial output writes
  leaves already-written bytes but never reports success (no rollback implied).

## 9. Current baseline gaps (see `current-state.md`)

- ISP/LDC/HSM run inline in `write_reg()`; no BUSY visibility, no timing profile, no `on_irq_change` callback.
- IRQ wires refresh only after MMIO access or reset.
- `RegTlmBridge` now validates payload/command/range and `RemoteMemory` rejects null/out-of-range transfers
  (hardening 2026-12-31), but the bridge still uses host-endian `memcpy` and has no configurable access delay;
  `RemoteMemory` discards per-chunk TLM delay and byte accounting via `SecureMemory` bool cannot report partial
  bytes in a failing chunk.
- Hardening 2026-12-31: HSM AES-CTR validates source/IV/destination in 64-bit; Key Vault uses `OPENSSL_cleanse`;
  BootCtrl/RemoteOtp propagates OTP failures to `BAD_ARG` and clears the digest at START.
- BootCtrl's `hmac_boot` overlap with asynchronous SIP commands remains undefined until Phase 4.
