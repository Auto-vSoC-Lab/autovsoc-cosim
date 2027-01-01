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

## Phase 5.5 guest MMIO extension

- `include/smmu/smmu_registers.h`/`src/smmu/smmu_registers.cpp`: guest-visible `SMMU_*` register block
  (`0x22300000`, QWP-1 proxy group dev 100), 32-bit aligned LOW/HIGH pairs, per-`requester_id` staging and
  snapshot state, commit-on-HIGH `SMMU_INV_CMD`, BUSY/ERROR/ERROR_CODE status, fault snapshot epoch/release,
  W1C scoping. `RequesterRegTlmBridge` carries the QWP-1 `CAP_BUSACCESS_EXT_REQUESTER_ID` value into the bank.
- `SystemMmu` guest context path decodes the 64-byte memory-resident context record from guest RAM through the
  dedicated direct `WalkerMemory` path (bypasses SMMU/firewall recursion). Context records are read on
  translation (no decoded context cache); TLB entries remain generation-tagged.
- Guest firmware (`firmware/hybrid_slice/`) proves the mandatory programming sequence, non-identity
  translation, stale-TLB rejection after invalidation, invalid-command error paths, fault/no-side-effect,
  per-vCPU requester isolation and legacy dev500/GICv3 IRQ delivery; see
  `docs/verification/phase5.5-report.md`.

## Limits / follow-up

- Reduced custom model; no ARM SMMUv3 descriptor/register compatibility claim.
- No optional decoded-context cache; no 8/16-bit guest data-abort vector test in firmware (QWP-1 host qtests
  cover proxy width/alignment rejection).
- Legacy QEMU route for ISP/LDC/SIP stays active until the guest writes the SystemC SMMU MMIO block; after
  activation the shared SystemC fabric + SMMU + QemuRamBackend master_id=0 direct route is used.
