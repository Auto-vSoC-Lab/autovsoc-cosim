# Terminology

Status: target glossary (2026-12-31)
Related: `timing-and-reset.md`, `current-state.md`, `docs/register-maps/*.md`.

- **Hardware IP**: a SystemC subsystem with its own MMIO register contract, job/command state machine, DMA/data
  path, IRQ/status logic, reset behavior and (in timed profile) configurable approximate timing. Not just a
  `read_reg()/write_reg()` class.
- **Baseline / Current baseline**: behavior of `autovsoc-cosim` @ `6c9adb3` as documented in `current-state.md`
  and `register-maps/`. Do not confuse with target behavior.
- **Target behavior**: behavior the refactor must implement (Phases 1–5).
- **Implemented evidence**: commands/results actually executed and captured in `verification/`.
- **Functional profile**: default simulation profile. Normative rule: a command/START MMIO write must return to
  the QEMU peer only after DONE/ERROR, result/status, successful output memory writes, and IRQ state are visible to
  the next MMIO transaction. No polling or extra `sc_start()` required by the peer.
- **Timed profile**: opt-in profile (`AUTOVSOC_PROFILE=timed`); command write returns with BUSY observable; worker
  completion is event-driven and delayed by configurable modeled latency; IRQ updates propagate through
  `on_irq_change` without waiting for another MMIO access.
- **Simulation estimate / TBD**: a configurable timing/clock value used only for the model, never a silicon
  frequency, bandwidth or cycle-accurate claim.
- **Model resource limit**: configurable bound introduced by the simulation model (e.g. ISP max stride, LDC max
  frame bytes, SIP max buffer) to keep allocations bounded. It is not an existing hardware ABI guarantee; defaults,
  error mapping and compatibility impact must be documented and tested.
- **Job context**: immutable snapshot of command registers latched when a job is accepted; a second command while
  BUSY must not mutate it.
- **Generation counter**: monotonically increasing per-module counter used to discard stale worker completions
  after reset or cancellation.
- **IRQ status / IRQ enable / IRQ output**: per-IP latched cause bits (`IRQ_STATUS`), delivery mask (`IRQ_ENABLE`),
  and level output `irq = (irq_status & irq_enable) != 0`.
- **IRQ latch retention**: START/COMMAND clears operation status/busy state as defined, but MUST NOT clear latched
  `IRQ_STATUS`; only W1C or reset clears it. A later error may coexist with an uncleared prior DONE bit. BootCtrl is
  the exception (its `run()` clears its own IRQ status at start).
- **`on_irq_change`**: IP callback invoked when IRQ-relevant state changes (completion, error, W1C, reset); wired to
  `AutoVSocCosimTop::update_irqs()` in each IP phase so Remote-Port IRQ wires update event-driven.
- **`master_id` (0/2/3)**: QEMU-machine-specific memory routing key (`system` 0, `isp` 2, `ldc` 3), not a generic
  Arm SMMU StreamID. In current QEMU, ISP/LDC master AddressSpaces sit behind SMMUv3 platform masters with fixed
  StreamID equal to the fabric master ID when translation is active; `master_id` 0 goes to system memory.
- **Legacy Remote-Port negotiation**: current QEMU peer advertises no capabilities in HELLO and uses the legacy
  v4.x busaccess layout. The bundled library supports optional extensions, but this bridge does not claim or depend
  on byte-enable/ATS/PASID/extended-attribute semantics.
- **Functional vs Timed completion guarantee**: see `timing-and-reset.md` for the normative contract and delay
  ownership policy.
- **Separate device**: TRNG, SecDebug and BootCtrl keep their own Remote-Port device IDs/windows/IRQ wires and are
  not merged into SIP.
