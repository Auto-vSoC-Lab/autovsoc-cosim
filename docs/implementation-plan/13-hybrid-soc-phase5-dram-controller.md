# Hybrid SoC Phase 5 — DRAM Controller and memory performance model

Status: planned (gated; not authorized until Phase 4 accepted)
Depends on: Phase 2 MemoryService, Phase 3 Fabric, Phase 4 SMMU; Phase 0 CPU-memory mode
Spec: spec §6.4, §16 Phase 5, §14.3 mandatory memory tests

**Post-phase gate:** acceptance of Phase 5 requires the Phase 5.5 bootable hybrid vertical slice
(`21-hybrid-soc-phase5.5-bootable-slice.md`) to pass before Phase 6+ implementation starts. DRAM size/model
must match the manifest/QEMU `-m` agreement and the memory accessibility matrix (no duplicate backing; CPU
bypass explicitly reported).

## Goal

Make DRAM a measurable shared resource for SystemC-initiated traffic with a configurable behavioral
controller/timing model, while honestly documenting that QEMU CPU traffic bypasses it in `qemu_direct`.

## Baseline constraints

- Phase 1/2 memory mode: DRAM bytes are QEMU-backed (`QemuRamBackend` → RemoteMemory); CPU accesses bypass
  SystemC fabric/controller. DRAM controller therefore times SystemC master requests only until CPU memory
  interception (architectural_fabric) is separately proven.
- Do not duplicate DRAM storage: controller is a timing/front-end model over `MemoryTarget`/QEMU backing; no
  second copy of guest DRAM bytes.
- Default values are MODEL DEFAULTS, configurable (not vendor specs): 1 controller (scale-up 4), 1 channel,
  4 banks/channel (scale-up 8–16), 128-bit bus, read command 12 ns, write 10 ns, activate 14 ns, precharge
  14 ns, row-active minimum 32 ns, write recovery 12 ns, 8 GiB/s modeled, queue depth 16.
- No cycle accuracy/PHY/analog claims; optional LLC/SLC only after CPU traffic visibility is proven.

## Model

- Address mapping: channel/bank/row/column from configurable address bits; per-bank/channel queues.
- Bank state: open-row tracking; row hit / closed-row / row-conflict classification; activate/precharge;
  read/write turnaround; data transfer time; scheduler policy (bounded, deterministic; default documented).
- Request flow: fabric request → decoder → controller queue → scheduler service → target memory service →
  response; queue wait/service time returned to fabric; counters for bytes, row hits/conflicts, latency,
  queue depth, bandwidth.
- Queue bounds from config (default 16/channel); backpressure/`QUEUE_FULL` per fabric contract; target
  errors propagate; partial burst/bank failure reported, no success on failure.
- Reset: DRAM bytes preserved; controller queue/bank state reset per reset domain; pending uncommitted
  requests cancel, committed writes remain.
- Trace/counters: `DRAM_REQ/ROW_HIT/CONFLICT/PRECHARGE/COMPLETE`, address/bank/row/bytes/master; no payload.

## Files

**Add:**
```text
include/memory/dram_timing.h
include/memory/dram_controller.h      src/memory/dram_controller.cpp
include/memory/dram_scheduler.h       src/memory/dram_scheduler.cpp
tests/memory/test_dram.cpp
docs/architecture/dram-controller.md
```

**Modify:** `include/infrastructure/soc_config.*` (memory timing/controller params), `src/platform/
autovsoc_top.cpp`, fabric target routing hook for DRAM/QEMU-backed target, `Makefile`, docs/traceability.

## Tasks

1. Add validated DRAM config schema (controller count ≥1, channels/banks/timing/queue bounds, address map fit).
2. Implement address mapping and open-row bank state/timing formulas.
3. Implement bounded per-bank queues and deterministic scheduling; return queue/service metadata.
4. Wrap controller in front of `QemuRamBackend`/`MemoryTarget` for SystemC transactions.
5. Add counters/trace and reset-domain behavior; document CPU bypass in manifest.
6. Tests and regression.

## Tests (mandatory memory matrix)

- Same request sequence with row-hit vs row-conflict produces expected deterministic timing difference.
- Write→read turnaround and write recovery modeled; data bytes identical across Functional/Timed profiles.
- Concurrent banks progress independently; conflicting masters/queue saturation increase wait or return
  `QUEUE_FULL` per policy.
- Cross-page/cross-bank transfer; address range/overflow safe; backend target error propagates accurately.
- Reset with queued/in-service requests: no stale completion/IRQ; DRAM bytes preserved; controller state reset.
- Existing ISP/LDC/SIP + QEMU qtests pass; CPU bypass explicitly reported in manifest.

## Acceptance gate

- Deterministic row hit vs conflict timing; bank contention/independence; queue bound/backpressure; same data
  in all profiles; CPU bypass label recorded.
- Phase 5 docs/traceability updated; Phase 6/7/8/10 entry criteria met (fabric + memory + timing services).

## Risks / TBDs

- CPU-vs-DMA contention studies are invalid with `qemu_direct`; must be labeled until CPU interception or
  TLM-native ISS is proven in a later phase.
- Controller parameter values are simulation estimates; exact vendor DRAM/PHY behavior remains `TBD-TRM`.
- Multi-controller scale-up requires address-map coordination and validated config; no hardcoded topology.
