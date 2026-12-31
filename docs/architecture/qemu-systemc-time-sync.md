# QEMU–SystemC time synchronization (Phase 0 prototype)

Status: Phase 0 prototype/report (2027-01-01) — **acceptance gate NOT met for async timed jobs**.
Baseline: QEMU `feature/autovsoc-v1` @ `2187f4bf45` rebuilt to `v11.2.0-369-g2187f4bf45`; cosim
`feature/hybrid-soc-phase0` based on `origin/main` (functional tests pass).

## Source evidence

- QEMU `hw/misc/autovsoc-rport.c`: busaccess packets carry `qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) - clk_base`;
  QEMU replies to `RP_CMD_SYNC` with its virtual clock; HELLO advertises **no capabilities** and uses legacy
  v4.x busaccess layout. QEMU does not initiate periodic sync requests.
- Cosim `remoteport_tlm` constructor is invoked with `blocking_socket=true` (`src/cosim_top.cpp`) and default
  `remoteport_tlm_sync_loosely_timed` (`third_party/.../remote-port-tlm.cc`). In that synchronizer
  `pre_any_cmd` is empty and `pre_sync_cmd` accounts QEMU time; QEMU→SystemC busaccess timestamps are not used
  to advance SystemC time. `post_any_cmd` only calls `sync()` when `can_sync`; the blocking SC_THREAD reads
  the socket inline and does not yield to other SystemC threads while waiting for the next QEMU packet.
- `remoteport_tlm_sync_untimed`/loosely-timed cap time advancement to the local quantum; SystemC time is
  otherwise advanced by TLM `delay` from `b_transport` (e.g. register access delay in timed profile).

## Prototype measurement

Probe: temporary external Python qtest client (not committed) launched the rebuilt QEMU in `-accel qtest` with
`rport-socket`, spawned `build/autovsoc-cosim` with `AUTOVSOC_PROFILE=timed AUTOVSOC_TRACE=1`, wrote `"abc"`
to guest RAM `0x80020000`, programmed HSM SHA-256 (`SRC=0x80020000`, `DEST=0x80020100`, `LEN=3`, command 1),
then polled STATUS/IRQ/RESULT while issuing `clock_step 500000` 20 times (QEMU virtual clock advanced to
10,000,000 ns):

- Observed: STATUS remained `0x1` (BUSY), RESULT_STATUS `0x0`, IRQ_STATUS `0x0` throughout.
- SystemC trace observed only `RESET_*` at `time_ns=0` and `JOB_ACCEPTED ip=sip ...` at `time_ns=50`; no
  worker progress, `JOB_DONE`, DMA or IRQ event appeared while QEMU continued running.
- Conclusion: the current execution model does **not** allow SystemC `SC_THREAD` async workers to progress
  while QEMU TCG continues executing/polling; timed async jobs stay BUSY indefinitely and QEMU/SysC time is
  not synchronized across boundary beyond per-transaction delay.

## Acceptance criteria status

| Property | Status | Evidence / reason |
|---|---|---|
| Causality | **Not met for async timed** | Async worker never runs after MMIO START/BUSY; functional path ordering is covered by existing 37 qtests but timed cross-boundary causality is unproven. |
| Monotonicity | **Partial** | Functional trace timestamps are non-decreasing (e.g. reset `time_ns=0`, job accepted `time_ns=110` in video qtest); no cross-boundary synchronized clock claim. |
| Deadlock | **Partial / blocked** | No QEMU/SysC deadlock observed in functional 37 qtests; timed async job effectively stalls (BUSY forever), which fails progress criterion. |
| IRQ ordering | **Functional only** | Existing functional qtests pass status/IRQ/W1C ordering; timed async status-before-IRQ not demonstrated because completion never occurs. |
| Timed job progress | **FAIL** | MMIO START → BUSY → QEMU resumes/polls (`clock_step` repeated) → no SystemC SC_THREAD wake/DMA/IRQ; trace stopped at `JOB_ACCEPTED`. |
| Repeatability | **Functional pass** | Repeated full 37/37 qtests and 5 standalone binaries pass on rebuilt QEMU; timed async repeatability blocked by progress failure. |

## Policy and required follow-up

- **Do not claim synchronized SoC-global CPU/SystemC time or working async timed DMA** on current baseline.
  Functional profile remains the only verified profile; timed async jobs are blocked/failing Phase 0 gate.
- Phase 0 acceptance gate is therefore **not satisfied** until a scheduler/sync fix is implemented and proven:
  likely make Remote-Port processing yield to the SystemC scheduler (non-blocking socket/event wait) and
  define/validate timestamp-based sync between QEMU virtual time and SystemC quantum/local time, plus explicit
  RP sync behavior and tests for the six acceptance criteria. This is a separate code work package before
  Phase 3/4/5.5 timed/fabric behavior; no QEMU source edit was made in Phase 0.
- Recommended initial policy until then: `qemu_direct` functional tests with per-transaction register delay;
  remote-port transport delay not separately modeled; host wall-clock never used for modeled time.
