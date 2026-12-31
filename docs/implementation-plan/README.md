# Hybrid SoC implementation plan (review branch)

Status: plan review (branch `plan/hybrid-soc`; documentation only, no code changes)
Controlling spec: `D:\Auto-vSoC-Lab\promts\autovsoc_hybrid_soc_hw_spec_v1.0.md`
(also referenced as `promts/autovsoc_hybrid_soc_hw_spec_v1.0.md` in the plan files)
Baseline: merged `origin/main` (`86737ec`; IP-centric refactor merged, previously `45704fc`)

## Plan files

- **Active Hybrid SoC plan set (this milestone):**
  - `07-hybrid-soc-overview.md` — audit summary, ownership/CPU/memory decisions, roadmap
  - `08-hybrid-soc-phase0-feasibility.md` — Phase 0 feasibility/docs/QEMU rebuild evidence
  - `09-hybrid-soc-phase1-platform.md` — Phase 1 platform skeleton/config/registries
  - `10-hybrid-soc-phase2-memory-service.md` — memory targets/MemoryService/QemuRamBackend
  - `11-hybrid-soc-phase3-dma-fabric.md` — shared DMA fabric/arbitration/timing
  - `12-hybrid-soc-phase4-smmu-firewall.md` — System MMU L1/security firewall
  - `13-hybrid-soc-phase5-dram-controller.md` — DRAM controller/timing model
  - `14-hybrid-soc-phase6-core-ip-camera.md` — core IP migration + camera/CSI pipeline
  - `15-hybrid-soc-phase7-system-control-mhu-irq.md` — clock/reset/power/MHU/IRQ/timestamp/system DMAC
  - `16-hybrid-soc-phase8-npu-display.md` — NPU + display/media
  - `17-hybrid-soc-phase9-sail-scp.md` — SAIL DCLS/Safety Monitor + SCP
  - `18-hybrid-soc-phase10-hsio-peripherals.md` — PCIe/UFS/Ethernet/CAN/PTP + peripherals
  - `19-hybrid-soc-phase11-verification.md` — full verification/performance/release
- **Historical (completed) IP-centric refactor plan set:** `00-overview.md`..`06-phase5-integration.md`.

## Authorization state

Only Phase 0 documentation/evidence and Phase 1 platform skeleton are authorized after review. Phase 2–11 are
detailed roadmaps gated on prior phase acceptance and user review. Review this branch/plan before any code is
edited; code implementation will occur on a separate branch from `origin/main`.

## Key review points

- QEMU source HEAD `2187f4bf45` vs built binary `v11.2.0-368-gb39a05ad79-dirty` — rebuild required in Phase 0.
- Phase 0/1 CPU memory mode = `qemu_direct`; CPU RAM/fetch bypasses SystemC; `architectural_fabric` gated.
- Spec §7 proposed address map conflicts with actual QEMU machine (UART/PL080/CANFD/GIC/SMMU/DPU/GPEX ECAM);
  Phase 1 must derive `SocAddressMap` from actual QEMU constants + legacy `DeviceMap`.
- QEMU `autovsoc-v1` already has 2× `cortex-a720ae`, 2× `cortex-r52`, 2× `cortex-m85`; capability gaps
  (A720AE TCG model caveats, R52 TCG model, M85 no-PACBTI/no-cache/TCM mismatch) must be recorded.
- Ownership transfer gates: QEMU currently owns CSI/DPU/OTP/GIC/PL080/mailbox/sysctrl/etc.; no duplicate owner
  at the same address/state — coordinated QEMU migration is required before SystemC takes over a window.
