# Hybrid SoC Phase 4 — System MMU and security firewall

Status: planned (gated; not authorized until Phase 3 accepted)
Depends on: Phase 3 (`11-hybrid-soc-phase3-dma-fabric.md`), Phase 1 address/map/registries
Spec: spec §5, §4.4, §16 Phase 4

## Goal

Add DMA translation/protection for SystemC fabric masters: StreamID-to-context mapping, bypass/translate/abort,
MMU-L1 4 KiB translation, TLB/invalidation, permissions/security, fault reporting; no double translation with
QEMU CPU/SMMU.

## Ownership decision (baseline constraint)

- Current QEMU owns a `arm-smmuv3` POC at `0x1200_0000` and routes legacy Remote-Port masters 2/3 through
  DMA fabric master AddressSpaces to platform masters with fixed StreamID = fabric master id (PL080=0, CSI=1,
  ISP=2, LDC=3, DPU=4).
- SystemC SMMU is authoritative only for SystemC fabric masters (new `stream_id` namespace, e.g. ISP 0x010,
  LDC 0x011, ...). Never translate a request twice: if QEMU already translated a legacy master path, SystemC
  bypasses/does not own that stream; migration of each legacy master requires coordinated QEMU change and test.
- QEMU CPU stage-1 MMU stays QEMU-owned; SystemC DMA SMMU never translates QEMU CPU physical accesses.

## Review corrections (plan review 2026-12-31) — mandatory Phase 4 scope

Plan review requires the translation pipeline and table format to be unambiguous
(`20-hybrid-soc-integration-contracts.md` §4):

- **Translate-then-split ordering:** split a request at **IOVA 4 KiB page boundaries before translation**
  and translate each segment separately (each segment has one page/context/PA mapping); after translation
  split at **physical region/target boundaries** before fabric burst splitting. Never translate a
  multi-page request with one descriptor result; never let a physical segment cross a target/region
  boundary. Partial completion across segments reports completed bytes/bursts and stops on first fault with
  no side effect for the faulting segment. Tests cover multi-page IOVA spans with non-contiguous PFNs and a
  translated PA range crossing two regions.
- **MMU-L1 descriptor and programming model (must be specified before implementation):**
  - page size 4 KiB; configurable validated input/output address widths (default 40-bit IOVA/40-bit PA,
    documented per profile);
  - level-0 (bypass/abort/identity/table pointer) and level-1 leaf descriptor layout, little-endian memory
    encoding, alignment/valid/type bits, output address field, read/write/privilege/security permission bits,
    invalid/reserved-bit handling, fault reason encoding (unmapped/descriptor-invalid/permission/address-size);
  - context/StreamTable registers or MMIO programming model: StreamID, mode (BYPASS/TRANSLATE/ABORT), table
    base alignment, input/output width, allowed security state, R/W, fault IRQ enable, context generation;
  - invalidation: context-wide and range (IOVA start/size, page granularity, TLB tag generation), command
    ordering relative to in-flight transactions;
  - walker memory path: descriptor fetch through a dedicated direct memory route that bypasses SystemC
    SMMU/firewall recursion (e.g. `QemuRamBackend` master0/direct or explicit MemoryService target), never
    through the translating path; walker timing accounted explicitly (no hidden double timing);
  - no stage-2/substream/full SMMUv3 compliance claim; L0/L1 subset only.
- **QEMU/SystemC SMMU coordination:** one SMMU authoritative per stream. Document and test the ownership
  table; SystemC SMMU translates only SystemC-fabric-owned streams using the approved pre-translated/direct
  QEMU route; legacy QEMU-translated masters bypass SystemC SMMU; CPU stage-1 MMU remains QEMU. No double
  translation or double fault accounting. Decision D3 route from Phase 3 is a prerequisite for migrating any
  legacy stream.
- **Firewall before SMMU:** master identity → firewall → SMMU → decode → arbitration → target; a denial at
  any stage never reaches memory/target (sentinel tests for each fault class).

## Scope

- MMU-L0/L1 default: identity/bypass, StreamID isolation, permissions, fault event; 4 KiB pages mandatory,
  configurable validated input/output address widths.
- Stream table/context: StreamID, enable, mode (BYPASS/TRANSLATE/ABORT), translation table base, address widths,
  allowed security state, R/W permissions, optional substream enable, fault IRQ enable, context generation.
- Translation: descriptor fetch through a defined memory interface; valid/invalid descriptor, permission denial,
  address-size violation, unmapped stream distinct faults; TLB tagged by StreamID/context generation/input page;
  context-wide + range invalidation; deterministic TLB/page-walk/fault; reset clears transient TLB state,
  retained config explicit.
- Security firewall pre-check ordering (documented consistently): master identity → firewall → SMMU → decode →
  arbitration → target → response/fault. No request reaches memory after translation/permission failure.
- Fault record: StreamID, logical master, IOVA, PA if available, access type, security, reason, transaction ID,
  timestamp, IRQ latch; fault prevents target side effects (destination sentinel tests).
- Counters: TLB hits/misses, page-walk count, fault count; trace events `TLB_HIT/MISS`, `PAGE_WALK`,
  `FAULT`, `INVALIDATE` (no payload/secret).

## Files

**Add:**
```text
include/smmu/system_mmu.h
include/smmu/stream_table.h       src/smmu/stream_table.cpp
include/smmu/translation_context.h
include/smmu/descriptor.h          # MMU-L1 descriptor encode/decode/validate
include/smmu/page_table_walker.h   src/smmu/page_table_walker.cpp
include/smmu/tlb.h                 src/smmu/tlb.cpp
include/smmu/fault_queue.h         src/smmu/fault_queue.cpp
include/interconnect/firewall.h    src/interconnect/firewall.cpp
tests/smmu/test_smmu.cpp
docs/architecture/smmu-contract.md   # descriptor format, programming model, ownership table
```

**Modify:** `include/infrastructure/soc_config.*` (smmu profile/streams), Phase 3 fabric pipeline (insert
firewall/SMMU before decode per ownership), Phase 1 IRQ router (`smmu_fault` source), `Makefile`,
docs/verification. Config stream entries must validate unique StreamID, valid modes/widths, context base
alignment, non-overlapping contexts.

## Tasks

1. Define StreamTable/context configuration + validation; bind to `DmaMasterRegistry` stream IDs (never
   legacy QEMU master ID as StreamID).
2. Specify MMU-L1 descriptor format/programming model/walker bypass route in `smmu-contract.md`; implement
   descriptor encode/decode/validate + `PageTableWalker` over a direct memory route (no SMMU/firewall
   recursion).
3. Implement MMU-L0 bypass/abort + permissions; fault queue/IRQ latch.
4. Implement IOVA page-boundary pre-split/per-segment translation, post-translation physical region-boundary
   split, TLB (generation tags), context/range invalidation, address-size checks.
5. Insert firewall/SMMU into fabric ingress before address decode; enforce fault-before-side-effect.
6. Add fault counters/IRQ routing and trace events; document QEMU vs SystemC owner per stream/path.
7. Tests for all fault classes, multi-page/non-contiguous translation, region-crossing PA, and negative
   no-side-effect cases.

## Tests

- `test_smmu`: bypass passes identity; translate maps IOVA→PA; abort denies; unconfigured stream fault;
  wrong StreamID/context denied; R/W/secure permission matrix; descriptor layout/endian/reserved-bit validation;
  4 KiB page boundaries; multi-page IOVA span with non-contiguous PFNs translated per segment; translated PA
  range crossing two physical regions splits at region boundary; invalid descriptor; address-size violation;
  TLB hit/miss + invalidation (context/range); generation change invalidates stale TLB; walker bypass route
  observed (no recursive SMMU/firewall entry); reset clears TLB, retains configured contexts; fault IRQ latch/W1C.
- Fault no-side-effect: destination sentinel unchanged on translation/permission/firewall fault.
- Double-translation guard tests: legacy QEMU-translated master path bypasses SystemC SMMU; SystemC-owned
  stream not passed through QEMU SMMU.
- Regression: legacy 5 test binaries + QEMU 37/37 pass; Functional profile unchanged.
- Trace: fault/tlb trace has identity/addresses/counts only, no payload.

## Acceptance gate

- Bypass/translate/abort and permission tests pass; invalidations work; faults never reach memory.
- No double translation; owner table per stream documented and tested.
- Phase 4 docs/traceability updated; Phase 5 entry: DRAM controller can use SMMU/fabric outputs.

## Risks / TBDs

- QEMU SMMUv3 POC ownership overlap (legacy masters 2/3); migration requires coordinated QEMU patch and
  qtests before SystemC SMMU can own those streams.
- Stage-2/substream/TLB-L2/L3 full SMMUv3 compliance is out of scope (MMU-L1 default).
- Page-table memory backend is fixed to the direct walker route defined in `smmu-contract.md` (QEMU RAM via
  `QemuRamBackend` master0/direct or an explicit MemoryService target); page-walk timing is explicit in the
  fabric accounting (no hidden double timing).
