# QEMU–SystemC time synchronization (Phase 0 prototype)

Status: Phase 0 prototype/evidence (2027-01-01) — **async timed worker progress passes after the
non-blocking Remote-Port scheduler fix**; no synchronized global-clock claim.
Baseline: QEMU `feature/autovsoc-v1` @ `2187f4bf45` rebuilt to `v11.2.0-369-g2187f4bf45`; cosim
`feature/hybrid-soc-phase0` based on `origin/main` (`86737ec`).

## Source evidence

- QEMU `hw/misc/autovsoc-rport.c`: busaccess packets carry `qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) - clk_base`;
  QEMU replies to `RP_CMD_SYNC` with its virtual clock; HELLO advertises **no capabilities** and uses legacy
  v4.x busaccess layout. QEMU does not initiate periodic sync requests.
- Cosim `remoteport_tlm` uses the default `remoteport_tlm_sync_loosely_timed` synchronizer
  (`third_party/.../remote-port-tlm.cc`). In that synchronizer `pre_any_cmd` is empty and `pre_sync_cmd`
  accounts QEMU time; QEMU→SystemC busaccess timestamps are not used to advance SystemC time. SystemC time
  advances within its own domain via TLM delays/quantum and is not QEMU virtual time.
- **Scheduler requirement found by prototype:** constructing `remoteport_tlm` with `blocking_socket=true`
  (`src/cosim_top.cpp`) makes the Remote-Port SC_THREAD block in socket reads while QEMU runs, starving other
  SystemC threads: timed-profile async jobs stayed BUSY with no worker progress. Changing this to
  `blocking_socket=false` makes `rp_process` wait on `rp_pkt_event` and yield to the SystemC scheduler after
  each packet; the `SC_THREAD` worker then runs and completes while QEMU continues guest execution/polling.

## Prototype measurement

Probe: temporary external Python qtest client (not committed) launched rebuilt QEMU in `-accel qtest` with
`rport-socket`, spawned `build/autovsoc-cosim` with `AUTOVSOC_PROFILE=timed AUTOVSOC_TRACE=1`, wrote `"abc"`
to guest RAM `0x80020000`, programmed HSM SHA-256 (`SRC=0x80020000`, `DEST=0x80020100`, `LEN=3`, command 1),
polled STATUS/IRQ/RESULT, and issued `clock_step 500000` (QEMU virtual clock to 500,000 ns):

- Before scheduler fix (`blocking_socket=true`): STATUS stayed `0x1` (BUSY), IRQ/RESULT stayed 0 through
  10,000,000 ns of QEMU virtual time; SystemC trace stopped at `JOB_ACCEPTED` (`time_ns=50`).
- After scheduler fix (`blocking_socket=false`, two identical runs):
  - POLL 0: STATUS `0x1`, IRQ `0x0`, RESULT `0x0` (MMIO START returns BUSY while QEMU resumes).
  - After `clock_step 500000` (QEMU virtual clock 500,000 ns): POLL 1: STATUS `0x0`, IRQ `0x1`,
    RESULT `0x0`.
  - SystemC trace: `JOB_ACCEPTED` at `time_ns=50`, `JOB_DONE` at `time_ns=955` in both runs.
  - Therefore the SystemC worker progressed to DMA/completion and published status/result/IRQ before the CPU
    read; QEMU virtual time and SystemC time remain separate domains (500,000 ns vs 955 ns — no alignment or
    global-clock claim).
- Regression after the scheduler fix: clean `make test` 5 standalone binaries pass; full QEMU
  `autovsoc-v1-test` 37/37 pass (exit 0).

## Acceptance criteria status

| Property | Status | Evidence / reason |
|---|---|---|
| Causality | **Pass (tested scope)** | Status/result/IRQ published at 955 ns before guest read; trace order reset→accepted→done; no out-of-order observation. |
| Monotonicity | **Pass (per-domain)** | SystemC trace timestamps non-decreasing (0→50→955); QEMU `clock_step` returns monotonic virtual time (500,000 ns). Clocks are independent domains, not synchronized. |
| Deadlock | **Pass (tested scope)** | Two repeated timed probes complete; full 37/37 functional qtests pass with no hang. |
| IRQ ordering | **Pass (tested scope)** | Status cleared and IRQ_STATUS done-bit set before the next guest read observed completion; functional qtests cover IRQ/W1C routing. |
| Timed job progress | **Pass after fix** | MMIO START → BUSY → QEMU resumes/polls (`clock_step`) → SystemC SC_THREAD wakes → DMA/completion (`JOB_DONE` at 955 ns) → guest reads done/IRQ. |
| Repeatability | **Pass (tested scope)** | Two timed probe runs produced identical status sequence and trace timestamps (50/955 ns); 37/37 and 5 binaries repeat deterministically. |

## Policy and remaining limits

- **Required scheduler policy:** `remoteport_tlm` must be constructed with non-blocking socket processing
  (`blocking_socket=false`) so SystemC workers can progress while QEMU continues executing; keep
  `remoteport_tlm_sync_loosely_timed` as the initial sync mode (transaction-boundary sync, no global-clock
  claim).
- QEMU virtual time and SystemC `sc_time` are independent domains; no synchronized SoC-global timestamp is
  claimed. QEMU timestamps in RP packets are available for a future explicit time-sync extension; current
  policy does not use them to advance SystemC time.
- Remote-Port transport delay is not separately modeled; per-transaction register delay and timed IP delays
  remain the modeled latency.
- Host wall-clock is never used for modeled timestamps; time jump/quantum behavior must be revalidated when
  extending QEMU/SystemC bridge functions or adding new timed infrastructure.
