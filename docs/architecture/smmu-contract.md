# SystemMMU contract (Phase 4)

Status: core MMU-L1 model implemented (2027-01-01); reduced custom model, **not ARM SMMUv3 compatible**.

## Implemented model

- `include/smmu/descriptor.h`/`src/smmu/descriptor.cpp`: 64-bit little-endian reduced MMU-L1 descriptors:
  table (`V`/`TABLE`/OA[39:12], reserved bits zero), leaf (`V`, `TABLE=0`, `R`, `W`, `U`, `S`, `NS`,
  OA[39:12], reserved bits zero; `W=1` with `R=0` invalid), encoders for tests.
- `include/smmu/translation_context.h`: 40-bit IOVA/PA defaults (32..40 validated), modes ABORT/BYPASS/
  TRANSLATE, per-stream permissions/security masks, TTBR 8 KiB alignment, walker window validation,
  stream table with per-stream/global generations.
- `include/smmu/page_table_walker.h`: 3-level 4 KiB walk (L0[39:30], L1[29:21], L2[20:12]) over a dedicated
  `WalkerMemory` read-only path. Enforces walker window/8-byte alignment, descriptor reserved/type checks,
  leaf R/W/U/S/NS permissions, context permissions/security, and output width.
- `include/smmu/tlb.h`: TLB entries carry stream/IOVA/PA/page permissions/global and context generation tags;
  lookup rejects stale generation; ALL/CONTEXT/RANGE invalidation; hit/miss counters.
- `include/smmu/fault_queue.h`: first-fault sticky latch, late-fault count/overflow while latched, per-requester
  snapshot epoch copying record/overflow, explicit release, W1C clears only global latch/overflow/IRQ state and
  preserves active snapshots, reset clears all.
- `include/smmu/system_mmu.h`: `DmaSmmuHook` implementation (`translate` at fabric stage 4); `ENABLE=0`
  explicit ABORT (`SMMU_DISABLED`); CONTEXT/ALL bump generations and clear TLB/context state; RANGE validates
  4 KiB alignment/page count ≤1,048,576/no 40-bit wrap and removes range entries without generation bump.
- `include/interconnect/firewall.h`: stage-2 pre-translation IOVA-range/master policy and stage-6 physical
  region policy; both implement the fabric hook interfaces.

## Tests

`tests/smmu/test_smmu.cpp` (`build/test_smmu`): descriptor encode/decode/reserved/W-without-R, context
validation, walker translation/TLB hit/generation invalidation/range limits, permission/security/privilege
matrix, BYPASS/ABORT/unknown/disabled, walker range fault, first-fault snapshot/W1C/release lifecycle, and
Firewall+DmaFabric+SystemMmu integration (IOVA 0x2000 → PA 0x80000000, pre-IOVA/post-region denial no side
effect).

## Phase 4 limits / follow-up

- This is a reduced host-side model: guest MMIO register bank (`SMMU_*` registers, 32-bit LOW/HIGH access,
  requester_id transport, INV_STATUS/FAULT register layout) and guest RAM StreamTable format are defined in
  plan docs 12/20 but **not yet implemented**; QWP-1 is required for guest-visible SMMU MMIO.
- No context cache implementation yet (generation model prepared); no full page table guest-memory test
  through QemuRamBackend in this slice; walker uses a direct `WalkerMemory` test double.
- ISP/LDC/SIP migration to SystemMmu remains gated on QWP-4; legacy path unchanged.
