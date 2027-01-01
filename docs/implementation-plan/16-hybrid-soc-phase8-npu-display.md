# Hybrid SoC Phase 8 — NPU and Display/Media

Status: implemented and verified reduced hardware-local/test-only models (2027-01-01; `build/test_npu`, `build/test_display`, `docs/ip-specs/{npu,display-media}.md`; QEMU DPU owner unchanged)
Depends on: Phase 3 fabric, Phase 5 DRAM timing, Phase 5.5 gate, Phase 7 clock/power/reset/IRQ, Phase 2
MemoryService
Spec: spec §8.3, §8.5, §16 Phase 8, §14.4/14.6

**Review corrections (plan review 2026-12-31):** new SystemC NPU/display devices use the Phase 1 manifest-driven
proxy descriptor, device-ID allocation namespace, IRQ aggregator/wire contract and control-client interface
(`20-hybrid-soc-integration-contracts.md` §1); clock/reset/power/IRQ/timestamp come from Phase 7 (single owner);
no ad-hoc QEMU proxy placement or new IRQ wire without coordinated QEMU-fork patch + qtest; gated/test-only
devices are not claimed QEMU-visible; DMA uses Phase 3 fabric/Phase 4 SMMU single-owner route with no double
translation; Phase 5.5 must pass first.

## Goal

Add reduced but real SystemC NPU and display/media subsystems with programming interface, bounded SRAM,
descriptor/queue behavior, DMA via shared fabric/MMU, IRQ/reset and deterministic golden outputs.

## Baseline/ownership gate

- No NPU/GPU/Codec/DPU-SystemC models exist today. QEMU owns `autovsoc-dpu` at `0x2300_0000` (plus CSI);
  target DPU is SystemC. Before enabling SystemC DPU at that window, QEMU DPU must be removed/disabled in a
  coordinated QEMU patch + qtests or placed at a non-conflicting test aperture; no duplicate owner.
- New NPU/GPU/Codec/DSC/eDP/SLC registers/windows must be assigned from free ranges in Phase 1 `SocAddressMap`
  (spec §7 proposal is not authoritative where it conflicts with QEMU/legacy map).
- All DMA uses registered logical masters/StreamIDs via Phase 3 fabric/Phase 4 SMMU; no ad-hoc DMA/timing.

## NPU scope (reduced)

- One NPU, one scheduler/descriptor queue, four abstract compute lanes/tiles, 1 MiB local NPU SRAM.
- INT8/INT16; max tensor buffer 8 MiB/command (`MODEL DEFAULT`); bounded allocation and validation before
  allocation.
- Supported functional ops: copy, matrix multiply, convolution, depthwise convolution, ReLU, pooling, simple
  element-wise operations. Host CPU may compute but command semantics/memory traffic must use local SRAM/DMA
  interfaces.
- Descriptor fields: opcode, flags, source/destination/weights IOVA, dimensions/strides, data types, operation
  parameters, stream/context ID, completion token.
- Required behavior: queue depth/accept/reject, BUSY/status, DMA fetch/store, SRAM bounds, deterministic output,
  reset cancellation, completion/error IRQ, bytes/operations/time counters.
- Registers: version/capability identity, control, status (busy/done/error), descriptor/queue regs, IRQ
  status/enable/W1C, error/counters; full map documented before coding (`docs/register-maps/npu.md`).

## Display / media scope (reduced)

| Block | Reduced functional scope |
|---|---|
| GPU | Command-based 2D/compute abstraction: copy, fill, blit, simple composition |
| Video Codec | Frame/bitstream queue; pass-through or optional software codec backend (feature-detected, no mandatory dependency) |
| DPU | Plane composition, scaling, format conversion, output scheduling; 1 DPU, 2 planes, 1 display output |
| DSC | Functional encode/decode or packet-size abstraction |
| eDP Controller / PHY | Link training state, mode config, frame handoff; protocol-level link abstraction |
| SLC | Shared cache/performance abstraction (performance-only, no coherency claim) |

- Reduced config: one GPU command engine, one DPU/two planes, one display output, one codec, 512 KiB local
  display/GPU SRAM. Formats RGB888, XRGB8888, NV12, YUV420 only where conversion is implemented; 720p30 default,
  1080p optional (`MODEL DEFAULT`).
- GPU/DPU/Codec DMA via fabric/SMMU; DPU consumes ISP/LDC output buffer; frame underflow/overflow visible;
  host display sink is not hardware owner.
- Required behavior: register/command interface, queue depth/accept/reject, BUSY/status, bounded buffers,
  IRQ/W1C, reset/cancel, error status (`UNSUPPORTED` for unsupported op/formats), trace/counters.

## Files

**Add:**
```text
include/ips/npu/npu_ip.h          src/ips/npu/npu_ip.cpp
include/ips/npu/npu_scheduler.h   src/ips/npu/npu_scheduler.cpp
include/ips/npu/npu_engine.h      src/ips/npu/npu_engine.cpp
include/ips/npu/npu_sram.h        src/ips/npu/npu_sram.cpp
include/ips/display/gpu_ip.h      src/ips/display/gpu_ip.cpp
include/ips/display/dpu_ip.h      src/ips/display/dpu_ip.cpp
include/ips/display/codec_ip.h    src/ips/display/codec_ip.cpp
include/ips/display/dsc_ip.h      src/ips/display/dsc_ip.cpp
include/ips/display/edp_ctrl.h    src/ips/display/edp_ctrl.cpp
include/ips/display/slc.h         src/ips/display/slc.cpp
tests/npu/test_npu.cpp
tests/display/test_display.cpp
docs/register-maps/npu.md, gpu.md, dpu.md, codec.md, dsc_edp.md
docs/ip-specs/npu.md, display-media.md
```

**Modify:** `soc_address_map`/configs (new regions), `AutoVSocTop` composition, fabric master registry
entries (npu_dma 4, gpu_dma 5, display_dma 6, codec_dma 7, with separate StreamIDs), Makefile/tests,
requirements-to-tests. QEMU DPU owner migration as separate coordinated QEMU-fork change.

## Tasks

1. Define NPU/GPU/DPU/Codec/DSC/eDP/SLC register maps, command/descriptor formats, capability manifest and
   unsupported-operation behavior (explicit `UNSUPPORTED`, never fake success).
2. Implement NPU scheduler/queue/engine/SRAM + golden ops; DMA through fabric + SMMU context.
3. Implement GPU copy/fill/blit/composition; DPU two-plane pipeline/scaling/formats; output sink interface.
4. Implement Codec queue/pass-through/optional backend feature detection; DSC/eDP state machines.
5. Connect video path: ISP/LDC output → DPU/NPU/Codec; shared SRAM bounds/backpressure.
6. Add tests, GDB/trace counters, docs; resolve QEMU DPU owner transfer or gate.

## Tests

- NPU: INT8 matmul/conv golden, depthwise/ReLU/pooling/copy, descriptor error, SRAM overflow, DMA/MMU fault,
  BUSY/IRQ/reset cancellation, counters; deterministic output.
- GPU: blit/fill/composition; command queue full/error; DMA fault.
- DPU: two-plane composition, scaling/format conversion, underflow/overflow events; ISP/LDC→DPU output golden.
- Codec: queue/status/pass-through; unsupported op explicit error.
- DSC/eDP: state transitions/link training/mode config; reset/cancel.
- No fake-success tests for unsupported ops/features; bounded allocation/overflow tests.
- Existing 5 standalone binaries + QEMU 37/37 pass.

## Acceptance gate

- NPU/GPU/DPU/Codec/DSC/eDP golden/error tests pass; deterministic outputs; one owner per window/state.
- Fabric/SMMU used for all subsystem DMA; no duplicate timing; existing legacy ABI regression green.
- Phase 8 docs/register maps/traceability updated; Phase 11 entry ready.

## Risks / TBDs

- Algorithm scope (exact NPU/GPU instructions, codec/DSC specs, formats) is implementation-defined reduced
  model; no proprietary ISA/formats claim; document unsupported operations explicitly.
- QEMU DPU/CSI ownership transition; address-map free-range selection for new IPs.
- Optional host codec/display backends must be feature-detected and never mandatory or a hardware owner.
