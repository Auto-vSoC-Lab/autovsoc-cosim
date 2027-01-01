# DMA routing and SMMU ownership (Phase 0)

Status: Phase 0 routing freeze (2027-01-01). One authoritative fabric and one SMMU per transaction path;
no double arbitration/timing/translation.

## Paths and ownership

| Path | Fabric owner | SMMU owner | QEMU Remote-Port master route | Notes |
|---|---|---|---|---|
| Legacy ISP/LDC compatibility before SMMU activation | QEMU `autovsoc-dma-fabric` | QEMU `arm-smmuv3` POC | 2/3 (unchanged) | Preserved for legacy qtests until guest writes SystemC SMMU MMIO block; ABI-identical. |
| Migrated ISP/LDC/SIP through SystemC fabric | SystemC `DmaFabric` | SystemC `SystemMmu` (or explicit BYPASS) | **Option A passed**: `master_id=0` direct to `address_space_memory` (QWP-4 qtest + source proof; never 2/3) | Active after guest touches SystemC SMMU MMIO; `FabricSecureMemory` routes IP DMA through the 9-stage fabric; guest firmware proof in `docs/verification/phase5.5-report.md`. |
| New NPU/GPU/DPU/Codec/camera masters | SystemC `DmaFabric` | SystemC `SystemMmu`/BYPASS | Same pre-translated/direct QWP-4 route | New logical master IDs/StreamIDs; no QEMU translation. |
| CPU direct load/store/fetch | QEMU TCG memory path | QEMU CPU MMU | N/A | Bypasses SystemC fabric; `qemu_direct` documented. |
| QEMU-native un-migrated masters (CSI/DPU/etc. while QEMU-owned) | QEMU | QEMU | QEMU internal | No SystemC ownership until owner transfer. |
| SMMU page-table walker | N/A | SystemC SMMU walker | Dedicated direct memory path bypassing stages 2–4/firewall/SMMU recursion (`QemuRamBackend` master0/direct or explicit MemoryTarget), restricted `STRTAB`/`WALKER_BASE+SIZE` windows, read-only privileged 8-byte fetches | Never re-enters firewall/SMMU; timing `T_page_walk_ns` explicit. |

## Namespace separation

- `logical_master_id` (plan 16-bit), `stream_id` (16-bit canonical; model defaults e.g. ISP 0x010, LDC 0x011),
  `qemu_remote_port_master_id` (legacy 0/2/3) and Remote-Port device IDs are separate namespaces.
- `requester_id` (16-bit CPU identity for per-requester LOW/HIGH staging/fault snapshots) is separate from
  `master_id` and StreamID; QWP-1 defines its transport (`CAP_BUSACCESS_EXT_REQUESTER_ID=5`).

## Canonical 9-stage SystemC DMA pipeline (Phase 3/4)

1. Master identity + request validation
2. Pre-translation firewall: master/StreamID/security/privilege/access/IOVA ranges only (no PA)
3. IOVA 4 KiB segmentation
4. SystemSMMU translation + per-segment permissions
5. Physical address decode
6. `PostTranslationPolicy` + physical region/target boundary split
7. Burst/beat split
8. Per-request per-target burst queues + standalone WRR primitive handshake + timing
9. Target memory service + target-level policy

## Timing ownership

DMA Fabric owns ingress/translation, per-request admission and NoC/link `T_fabric_transfer_ns` (link
bandwidth, not DRAM); Phase 5 DRAM controller owns ACT/PRE/RCD/RP, bank scheduling/queue, turnaround and DRAM
data burst inside `T_target_service_ns` (counted once). Remote-Port transport delay is not separately modeled
and follows the Phase 0 time-sync policy. `DmaFabric::submit()` is synchronous per request, so no integrated
multi-master WRR/queue contention or queue wait is modeled: stage 8 only sequences the submitted request's
bursts, `ArbitrationPolicy` is a standalone deterministic WRR primitive tested directly, `per_master_outstanding`
is not enforced, and `queue_wait_ns` is always `0`.

## Phase 4 implementation status

`include/smmu/system_mmu.h` implements the reduced MMU-L1 translation/TLB/fault model and `DmaSmmuHook`;
`include/interconnect/firewall.h` implements stage-2 pre-translation and stage-6 physical-region policy.
`tests/smmu/test_smmu.cpp` covers descriptor/walk/permission/invalidation/fault snapshot and
firewall+SystemMmu+fabric integration. Phase 5.5 adds the guest MMIO register bank (`SmmuRegisters`), QWP-1
requester transport, guest-RAM context records driven by real AArch64 firmware, and QWP-4 direct-route proof;
see `docs/verification/phase5.5-report.md`. No ARM SMMUv3 compliance claim.

## Phase 3 implementation status

`include/interconnect/dma_fabric.h` and `src/interconnect/dma_fabric.cpp` implement the pipeline with stage-2/3/4/6
hooks (`DmaFirewallHook`/`DmaSmmuHook`/`PostTranslationPolicy`, defaults ALLOW/BYPASS/ALLOW), payload
refcount/lifetime, 4 KiB/region/beat split, per-request burst admission, command-derived effective `access_type`,
and the standalone WRR primitive (`ArbitrationPolicy`). `submit()` is synchronous per request and does not
schedule concurrent masters; `per_master_outstanding` is not enforced and `queue_wait_ns` is always `0`.
`tests/fabric/test_fabric.cpp` covers stage order, hook denial no-side-effect, command→`access_type` derivation,
partial error accounting, queue-full, standalone `ArbitrationPolicy` WRR units and timing formula.
Phase 5.5 completes the ISP/LDC/SIP fabric adapter (`FabricSecureMemory`) after QWP-4; the legacy QEMU route
remains only as pre-activation compatibility for legacy ABI qtests.
