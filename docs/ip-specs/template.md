# IP specification template

Use this outline for every document in `docs/ip-specs/`. Label each section/behavior as **Current baseline**,
**Target behavior**, or **Implemented evidence**. Never present planned behavior as current.

## Metadata header

```markdown
# <IP name> hardware IP specification

Status: baseline | target | implemented
Version: <n>  Date: YYYY-MM-DD
Implementation files: <paths>
QEMU source/qtest references: <paths/revisions>
Normative register map: ../register-maps/<ip>.md
Related architecture: ../architecture/timing-and-reset.md, ../architecture/terminology.md
```

## 1. Identity and compatibility

- Remote-Port device ID, MMIO base/size, IRQ wire index(es).
- Compatibility class/API names (e.g. `IspModule`, `LdcModule`, `HsmModule`), reset domain (device id).
- ABI freeze statement: offsets, commands, result codes, capability bits unchanged.

## 2. Scope and fidelity

- Supported operations; Functional vs Timed profile; approximate SystemC/TLM nature.
- Explicit non-goals (no RTL/cycle accuracy, no AXI/SMMU claims, no invented registers).
- Hardware parameters `TBD` and simulation estimates.

## 3. External interfaces

- MMIO register target (link register map), DMA/guest-memory interface + master ID, IRQ output + level formula,
  reset input/control path, clock/timing configuration, `on_irq_change` callback.

## 4. Register and command contract

- Link to `register-maps/<ip>.md`.
- Access policies, reset values, side effects, reserved offsets; command IDs/result/cap bits where applicable.
- Output/result publication ordering before IRQ.
- IRQ latch retention rule (START/COMMAND clears status/busy only; W1C/reset clears IRQ_STATUS; BootCtrl exception).

## 5. State machine and sequencing

- `IpJobState` RESET/IDLE/ACCEPTED/BUSY/DONE/ERROR; immutable job context.
- Busy-command behavior (reject/ignore without mutating active context; trace `JobRejectedBusy`).
- Functional completion guarantee (visible before command write returns) and Timed completion guarantee (BUSY
  observable, event-driven completion).
- Reset cancellation via generation counter; no stale IRQ/output.

## 6. Internal architecture and data path

- Register bank, job/command controller, DMA channel/stages, processing stages/engines, timing model, IRQ controller.

## 7. Functional semantics

- Formats and byte order (explicit); buffer layout and strides; algorithm/fixed-point details; padding and boundary
  behavior; deterministic output padding; output visible before IRQ.

## 8. Validation and error model

- Null/config checks; dimension/length/format checks; 64-bit overflow checks; allocation limits (model resource
  limits); DMA/backend failure mapping; partial-transfer semantics (bytes may remain, never report success);
  internal diagnostics vs externally visible error bits/result codes.

## 9. Timing and resource limits

- Profile configuration; delay ownership policy (TLM delay vs `wait()` vs scheduled event); chunk size; buffer
  limits; simulation estimates/TBDs; no silicon-performance claims.

## 10. Reset, IRQ and security semantics

- Reset persistence/zeroization; IRQ latch/mask/W1C; callback/event behavior; sensitive-data logging rules
  (no key bytes/plaintext/payload dump); concurrency rules (e.g. `hmac_boot`).

## 11. Verification and traceability

- Register tests; algorithm/KAT/golden-vector tests (paths in `tests/`); DMA/error tests; timed/reset/IRQ tests;
  QEMU integration tests; `../verification/requirements-to-tests.md` references.

## 12. Limitations, TBDs and change history
