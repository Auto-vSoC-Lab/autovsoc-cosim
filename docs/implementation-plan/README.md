# Hybrid SoC implementation plan (review branch)

Status: plan review (branch `plan/hybrid-soc`; documentation only, no code changes)
Controlling spec: `D:\Auto-vSoC-Lab\promts\autovsoc_hybrid_soc_hw_spec_v1.0.md`
(also referenced as `promts/autovsoc_hybrid_soc_hw_spec_v1.0.md` in the plan files)
Baseline: merged `origin/main` (`86737ec`; IP-centric refactor merged, previously `45704fc`)

## Plan files

- **Active Hybrid SoC plan set (this milestone):**
  - `07-hybrid-soc-overview.md` — audit summary, ownership/CPU/memory decisions, roadmap
  - `08-hybrid-soc-phase0-feasibility.md` — Phase 0 feasibility/docs/QEMU rebuild evidence + integration
    contract/time-sync/address-map/memory/DMA-SMMU feasibility gates
  - `09-hybrid-soc-phase1-platform.md` — Phase 1 platform skeleton/config/registries + manifest proxy/IRQ/
    control/address-map manifest/ownership schema contracts
  - `10-hybrid-soc-phase2-memory-service.md` — memory targets/MemoryService/QemuRamBackend + accessibility
    matrix/no-duplicate-backing/multi-chunk failure semantics
  - `11-hybrid-soc-phase3-dma-fabric.md` — shared DMA fabric/arbitration/timing, managed payload lifetime,
    region+4KiB split, DMA/SMMU single-owner routing (D3), ISP/LDC/SIP migration completes here
  - `12-hybrid-soc-phase4-smmu-firewall.md` — System MMU L1/security firewall + descriptor format/pre-split
    translation/walker bypass/single-owner coordination
  - `13-hybrid-soc-phase5-dram-controller.md` — DRAM controller/timing model
  - `14-hybrid-soc-phase6-core-ip-camera.md` — camera/CSI pipeline + RAW12 boundary/proxy/owner gate (no
    duplicate ISP/LDC/SIP migration)
  - `15-hybrid-soc-phase7-system-control-mhu-irq.md` — single owner clock/reset/power/MHU/IRQ/timestamp/system
    DMAC + SystemC→QEMU control endpoint contract + time-sync policy
  - `16-hybrid-soc-phase8-npu-display.md` — NPU + display/media
  - `17-hybrid-soc-phase9-sail-scp.md` — SAIL DCLS (two acceptance levels)/Safety Monitor + SCP endpoints
    using Phase 7 infrastructure; abstract CAN/Ethernet peer (no Phase 10 dependency)
  - `18-hybrid-soc-phase10-hsio-peripherals.md` — CAN/Ethernet first, then PCIe/UFS + PTP/peripherals (no
    reverse dependency on Phase 9; proxy/owner migration gates)
  - `19-hybrid-soc-phase11-verification.md` — full verification/performance/release including Phase 5.5 rerun,
    time-sync/integration-contract checks
  - `20-hybrid-soc-integration-contracts.md` — generic QEMU↔SystemC integration contract, memory ownership/
    accessibility matrix, DMA routing/SMMU ownership, time-sync feasibility, address-map manifest, dependency
    graph
  - `21-hybrid-soc-phase5.5-bootable-slice.md` — mandatory bootable real-QEMU vertical slice gate after Phase 5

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
- Review revision (2026-12-31): integration contracts (`20`) and Phase 5.5 bootable-slice gate (`21`) added.
  Generic manifest-driven QEMU proxy/device-ID namespace/IRQ aggregator/SystemC→QEMU control contract, memory
  accessibility matrix/no-duplicate backing, DMA/SMMU single-owner routing + pre-translated route decision D3,
  Phase 0 time-sync prototype/evidence and address-map manifest/QEMU drift test, Phase 3 owns ISP/LDC/SIP
  migration, Phase 7 is single owner of MHU/clock/reset/PLL/timestamp/IRQ, Phase 9 DCLS has Level 1/Level 2
  acceptance with abstract CAN/Ethernet peer and no Phase 10 dependency, Phase 10 prioritizes CAN/Ethernet and
  may run parallel with Phase 9 after interfaces are stable.
- Authorization: only Phase 0 documentation/evidence and Phase 1 platform skeleton are authorized after this
  revision is reviewed; Phase 2+ remains gated.
