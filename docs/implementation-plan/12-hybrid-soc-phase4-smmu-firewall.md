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

- **Canonical pipeline stages and ownership:** Phase 4 implements stages **2–4** of the single authoritative
  9-stage pipeline in `20-hybrid-soc-integration-contracts.md` §4.2–4.3, in exact order:
  1 master identity/request validation (Phase 3) → **2 security/firewall validation (Phase 4)** →
  **3 IOVA segmentation at 4 KiB boundaries (Phase 4 SystemMmu front-end)** → **4 SMMU translation and
  per-segment permissions (Phase 4 SystemMmu + PageTableWalker/TLB)** → 5 physical address decode (Phase 3) →
  6 physical region/target boundary splitting (Phase 3) → 7 burst/beat splitting (Phase 3) → 8 per-target
  queue/WRR/timing (Phase 3) → 9 target memory service (Phase 2/5). Phase 3 installs fixed hooks for stages
  2–4 with default ALLOW/BYPASS; Phase 4 replaces them without reordering. A denial/fault at any stage never
  reaches memory/target (sentinel tests for each fault class).
- **Translate-then-split ordering:** split a request at **IOVA 4 KiB page boundaries in stage 3 before
  translation**, translate/check each segment separately in stage 4 (one page/context/PA mapping per
  segment); stage 5 decodes the translated PA, stage 6 splits at physical region/target boundaries, and
  stage 7 burst-splits. Never translate a multi-page request with one descriptor result; never let a physical
  segment cross a target/region boundary. Partial completion across segments reports completed bytes/bursts
  and stops on first fault with no side effect for the faulting segment. Tests cover multi-page IOVA spans
  with non-contiguous PFNs and a translated PA range crossing two regions.
- **Concrete MMU-L1 ABI is frozen below** (`## MMU-L1 ABI`): descriptor bit fields, 40-bit IOVA indexing,
  3-level walk, permissions, reserved-bit faults, context/invalidation programming model and walker direct
  path/ranges/policy. Implement exactly that model; **do not claim ARM SMMUv3 compliance** (it is a reduced
  non-SMMUv3 model, no stage-2/substream/full SMMUv3 compatibility).
- **QEMU/SystemC SMMU coordination:** one SMMU authoritative per stream. Document and test the ownership
  table; SystemC SMMU translates only SystemC-fabric-owned streams using the approved pre-translated/direct
  QEMU route (QWP-4); legacy QEMU-translated masters bypass SystemC SMMU; CPU stage-1 MMU remains QEMU. No
  double translation or double fault accounting. QWP-4/D3 from Phase 3 must pass before migrating any legacy
  stream.

## MMU-L1 ABI (normative before Phase 4 implementation)

This is a **reduced, non-ARM-SMMUv3-compatible** SystemC DMA MMU-L1 model (no stage-2, substream, ARM
descriptor/register compatibility or SMMUv3 compliance claim). All multi-byte fields are **little-endian**;
all reserved bits must be zero on read for a descriptor to be valid.

### Address model and translation levels

- Page size fixed 4 KiB; IOVA width and PA width default **40 bits**, configurable validated range 32–40 bits;
  accesses with any bit above the configured input/output width set are an `ADDRESS_SIZE` fault.
- **3-level walk** (L0 root → L1 → L2 leaf), covering 40-bit IOVA [39:0]:

| Level | Table size | Index bits | IOVA index | Bits per entry | Entry span | Entry type |
|---|---|---:|---|---:|---:|---|
| L0 root | 1024 × 8 B = 8 KiB | 10 | `IOVA[39:30]` | 64 | 1 GiB | Table pointer |
| L1 | 512 × 8 B = 4 KiB | 9 | `IOVA[29:21]` | 64 | 2 MiB | Table pointer |
| L2 leaf | 512 × 8 B = 4 KiB | 9 | `IOVA[20:12]` | 64 | 4 KiB | Page leaf |
| Page offset | — | 12 | `IOVA[11:0]` | — | — | Byte offset |

- `IOVA[39:30]` indexes the L0 root table, whose 8 KiB-aligned base is supplied by the context record
  `TTBR`. Each valid L0 table descriptor supplies the 4 KiB-aligned L1 table base; each valid L1 table
  descriptor supplies the 4 KiB-aligned L2 table base; each L2 leaf supplies the 4 KiB-aligned PA page base.
  Root `TTBR` bits [12:0] must be zero (8 KiB alignment); L1/L2 table bases must be 4 KiB aligned (OA bits
  [11:0] are implicitly zero).

### Descriptor bit fields (64-bit little-endian)

**Table descriptor (L0 and L1 only):**

| Bits | Name | Meaning / validation |
|---|---|---|
| 0 | `V` | Valid; must be 1, else `DESCRIPTOR_INVALID`. |
| 1 | `TABLE` | Must be 1 for L0/L1 entries; 0 → `DESCRIPTOR_INVALID`. |
| 11:2 | reserved | Must be zero, else `DESCRIPTOR_INVALID`. |
| 39:12 | `OA[39:12]` | Next-level table physical base bits [39:12] (40-bit PA); must be 4 KiB aligned. |
| 47:40 | reserved | Must be zero (high PA bits beyond 40); non-zero → `ADDRESS_SIZE`/`DESCRIPTOR_INVALID`. |
| 63:48 | reserved | Must be zero, else `DESCRIPTOR_INVALID`. |

**Leaf page descriptor (L2 only):**

| Bits | Name | Meaning / validation |
|---|---|---|
| 0 | `V` | Valid; must be 1, else `DESCRIPTOR_INVALID`. |
| 1 | `TABLE` | Must be 0 for a leaf; 1 at L2 → `DESCRIPTOR_INVALID`. |
| 2 | `R` | Allow read; 0 denies read (`PERMISSION_DENIED`). |
| 3 | `W` | Allow write; `W=1` with `R=0` → `DESCRIPTOR_INVALID`; write with `W=0` → `PERMISSION_DENIED`. |
| 4 | `U` | 1 allows user-mode access; 0 restricts to privileged. Privileged access still requires `R`/`W` and security match. |
| 5 | `S` | 1 allows secure access. |
| 6 | `NS` | 1 allows non-secure access. If neither `S` nor `NS` is 1, access is denied (`PERMISSION_DENIED`); a request whose security state has no matching bit is denied. |
| 11:7 | reserved | Must be zero, else `DESCRIPTOR_INVALID`. |
| 39:12 | `OA[39:12]` | 4 KiB page physical base bits [39:12] (40-bit PA). |
| 47:40 | reserved | Must be zero (beyond 40-bit PA); non-zero → `ADDRESS_SIZE`/`DESCRIPTOR_INVALID`. |
| 63:48 | reserved | Must be zero, else `DESCRIPTOR_INVALID`. |

- Access type is read or write only; execute/atomic/exclusive/locked requests return explicit
  `UNSUPPORTED`/fault without target access (no atomic/ACE claim).
- Fault reason encoding (stable enum, reported in fault record/status): `STREAM_DISABLED`,
  `UNMAPPED_STREAM` (no context / StreamID out of table), `DESCRIPTOR_INVALID` (V=0, wrong type, reserved
  non-zero, `W=1/R=0`, bad table alignment), `PERMISSION_DENIED` (R/W/U/S/NS/RW context), `ADDRESS_SIZE`
  (IOVA/PA exceeds configured width), `WALKER_RANGE` (fetch outside permitted walker windows),
  `UNSUPPORTED` (access type/mode unsupported), `WALKER_TARGET_ERROR` (direct walker read error).
- PA for a segment = `(OA[39:12] << 12) | IOVA[11:0]`; the 4 KiB segment offset comes from the original
  IOVA.

### Context/StreamTable programming model

- A memory-resident stream context table at `SMMU_STRTAB_BASE` (40-bit PA, 4 KiB aligned), `SMMU_STRTAB_BYTES`
  (multiple of 64, 64..65536 bytes; default 16 KiB = 256 records). Record index = `stream_id`; valid
  `stream_id` is `0 .. (STRTAB_BYTES/64 - 1)`; out-of-range/unconfigured `stream_id` → `UNMAPPED_STREAM`.
- Each **64-byte context record** (little-endian) at `STRTAB_BASE + stream_id * 64`:

| Offset | Field | Bit fields / validation |
|---:|---|---|
| 0x00 | `CFG` (64-bit) | bit0 `ENABLE`; bits[2:1] `MODE` (`00=ABORT`, `01=BYPASS`, `10=TRANSLATE`, `11=reserved → config/fault`); bit3 `FIQ_EN`; bits[5:4] `SEC_ALLOWED` (`00=none`, `01=secure only`, `10=non-secure only`, `11=both`); bit6 `R_PERM`; bit7 `W_PERM`; bits[63:8] reserved zero. |
| 0x08 | `TTBR` (64-bit) | bits[39:13] root table PA[39:13] (8 KiB aligned; bits[12:0] zero); bits[63:40] reserved zero; required for `TRANSLATE`, ignored for `BYPASS`/`ABORT`. |
| 0x10 | `WALKER_BASE` (64-bit) | bits[39:12] permitted page-table pool/context-window base PA (4 KiB aligned); bits[63:40] zero; required for `TRANSLATE`. |
| 0x18 | `WALKER_SIZE` (64-bit) | bits[39:0] permitted walker window size in bytes (4 KiB aligned, non-zero for `TRANSLATE`); bits[63:40] zero; window must contain all root/L1/L2 page tables for the stream; stream table/context records are governed separately by `STRTAB_BASE`/`STRTAB_BYTES`; out-of-window fetches → `WALKER_RANGE`. |
| 0x20 | `WIDTHS` (64-bit) | bits[7:0] `INPUT_WIDTH` (32..40, default 40); bits[15:8] `OUTPUT_WIDTH` (32..40, default 40); bits[63:16] reserved zero; invalid width → config error/fault. |
| 0x28–0x3F | reserved | Must be zero; non-zero → config error/fault. |

- Context-level checks in `TRANSLATE`: `ENABLE=1`, `MODE=TRANSLATE`, `R_PERM/W_PERM` must allow the request
  access type (in addition to leaf `R/W`), `SEC_ALLOWED` must permit the request security state, and
  `FIQ_EN` controls fault IRQ assertion (fault record/latch still recorded). `BYPASS` performs identity
  mapping (PA=IOVA, stage-3 segmentation and stage-4 permission/security checks still apply via context
  `R_PERM/W_PERM` and `SEC_ALLOWED`); `ABORT` denies all with explicit fault. Internal
  `context_generation` increments on every accepted write/configuration change to a record; TLB entries
  tagged with old generation are invalidated/miss.
- **MMIO programming registers** (SystemC SMMU block; custom, not ARM SMMUv3 ABI):

| Offset | Register | Fields / semantics |
|---:|---|---|
| 0x000 | `SMMU_CTRL` | bit0 `ENABLE`; bits[31:1] reserved zero. Writes validate widths/mode/config. |
| 0x008 | `SMMU_STRTAB_BASE` | bits[39:0] table PA (4 KiB aligned); bits[63:40] reserved zero. |
| 0x010 | `SMMU_STRTAB_BYTES` | bits[16:0] bytes (multiple of 64, 64..65536); reserved zero. |
| 0x018 | `SMMU_INV_CMD` (write-only) | bits[1:0] opcode: `01=ALL`, `10=CONTEXT(stream_id)`, `11=RANGE(stream_id, IOVA, pages)`, `00=invalid`; bits[15:2] reserved; bits[31:16] `stream_id`; bits[63:32] reserved zero. |
| 0x020 | `SMMU_INV_IOVA` | bits[39:12] page-aligned IOVA start for `RANGE`; reserved zero. |
| 0x028 | `SMMU_INV_PAGES` | bits[20:0] page count for `RANGE` (1..1048576); reserved zero. |
| 0x030 | `SMMU_INV_STATUS` (RO) | bit0 `BUSY`, bit1 `ERROR`, bits[31:2] reserved; writing `INV_CMD` starts invalidation. |
| 0x040 | `SMMU_FAULT_STATUS` | bit0 `FAULT_LATCHED` (W1C), bit1 `IRQ`; bits[31:2] reserved. |
| 0x048 | `SMMU_FAULT_INFO` | fault reason enum (§ above), access type, mode; fields documented in register map. |
| 0x050 | `SMMU_FAULT_IOVA` | bits[39:0] IOVA; upper bits zero. |
| 0x058 | `SMMU_FAULT_PA` | bits[39:0] PA if available else 0. |
| 0x060 | `SMMU_FAULT_STREAM` | bits[15:0] StreamID; bits[31:16] logical master ID; context generation in upper field. |

- **Invalidation ordering:** `INV_CMD` takes effect for every request entering stage 3 after
  `INV_STATUS.BUSY` clears; requests already past stage 4 may complete with the old translation. Range
  invalidation covers `[IOVA, IOVA + pages*4 KiB)` page granularity and never wraps (>40-bit → `ERROR`).
  Reset clears TLB/transient state and fault latch; configured contexts/registers remain unless reset-domain
  policy explicitly clears them (document per reset domain).
- **Walker programming model / dedicated direct path:** `PageTableWalker` reads the context record, L0/L1/L2
  descriptors only through its dedicated direct `MemoryService` path (bypasses stages 2–4/firewall/SMMU
  recursion; no translating-path re-entry). Permitted ranges are exactly the configured
  `[STRTAB_BASE, STRTAB_BASE + STRTAB_BYTES)` and `[WALKER_BASE, WALKER_BASE + WALKER_SIZE)`; fetch
  addresses must be 8-byte aligned and within those ranges, else `WALKER_RANGE`. Access policy: read-only,
  privileged, no execute, no peripheral/MMIO target, no QEMU SMMU translation; walker writes are rejected.
  The direct path may use `QemuRamBackend`/`RemoteMemory` master0 direct route or an explicit SystemC
  `MemoryTarget` page-table backing. A TLB miss walks and accounts explicit `T_page_walk_ns`; a TLB hit
  accounts zero walk time. Algorithms/tests must follow this exact traversal and range policy.

## Scope

- MMU-L1 reduced model per `## MMU-L1 ABI`: identity/bypass/abort, StreamID isolation, permissions, fault
  event; 4 KiB pages mandatory; 3-level walk; configurable validated 32–40-bit input/output widths; not
  ARM SMMUv3 compatible.
- Stream table/context: StreamID, enable, mode (BYPASS/TRANSLATE/ABORT), translation table base, address widths,
  allowed security state, R/W permissions, optional substream enable, fault IRQ enable, context generation.
- Translation: descriptor fetch through a defined memory interface; valid/invalid descriptor, permission denial,
  address-size violation, unmapped stream distinct faults; TLB tagged by StreamID/context generation/input page;
  context-wide + range invalidation; deterministic TLB/page-walk/fault; reset clears transient TLB state,
  retained config explicit.
- Pipeline placement: firewall owns stage 2; SMMU owns stage 3 (IOVA 4 KiB segmentation) and stage 4
  (translation/per-segment permissions), inserted between Phase 3 stage-1 validation and stages 5–9, in the
  exact order in `20-hybrid-soc-integration-contracts.md` §4.2–4.3. No request reaches memory after
  firewall/translation/permission failure.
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

1. Define StreamTable/context records + MMIO registers exactly per `## MMU-L1 ABI`, with config validation;
   bind to `DmaMasterRegistry` stream IDs (never legacy QEMU master ID as StreamID).
2. Implement descriptor encode/decode/validate bit fields, 3-level walk, reserved/alignment/width checks,
   and `PageTableWalker` over its dedicated direct path with exact permitted windows/policy (no
   SMMU/firewall recursion); write `smmu-contract.md` from the normative ABI section.
3. Implement BYPASS/ABORT/TRANSLATE + context/leaf permissions, fault queue/latch/IRQ, fault reason encoding.
4. Implement stage 3 IOVA 4 KiB pre-split and stage 4 per-segment translation/permissions; stage 5–7 remain
   Phase 3 decode/region-split/burst-split; TLB generation tags, context/range invalidation, address-size
   checks, explicit `T_page_walk_ns` accounting.
5. Insert firewall (stage 2) and SMMU (stages 3–4) into fabric hook points in the fixed order before
   decode; enforce fault-before-side-effect; verify pipeline order tests.
6. Add fault counters/IRQ routing and trace events; document QEMU vs SystemC owner per stream/path and
   QWP-4 status.
7. Tests for all fault classes, concrete descriptor bit-field/reserved/endian cases, multi-page/
   non-contiguous translation, region-crossing PA, walker window/policy violations, and negative
   no-side-effect cases.

## Tests

- `test_smmu`: bypass passes identity; translate maps IOVA→PA via the 3-level walk; abort denies; unconfigured
  stream/out-of-table StreamID fault; wrong StreamID/context denied; R/W/U/S/NS/context permission matrix;
  descriptor bit-field/little-endian/reserved-bit/wrong-type/`W=1/R=0`/alignment validation; 40-bit IOVA
  index bits `[39:30]/[29:21]/[20:12]` and non-contiguous PFNs; 4 KiB page boundaries; multi-page IOVA span
  translated per segment; translated PA range crossing two physical regions splits at region boundary;
  address-size violations > configured width; invalid/unmapped/walker-range fault reasons; **walker permitted
  window checks** (STRTAB/WALKER_BASE+SIZE, 8-byte alignment, read-only/no-untranslated/peripheral reject);
  TLB hit/miss + invalidation (ALL/CONTEXT/RANGE, busy ordering, wrap reject); context-generation change
  invalidates stale TLB; walker direct route observed (no recursive SMMU/firewall entry); reset clears TLB,
  retains configured contexts; fault IRQ latch/W1C.
- Pipeline-order/fault-ordering tests: stages 1→2→3→4→5→6→7→8→9 with hook/observer instrumentation; firewall
  pass then SMMU fault never reaches decode/target; SMMU pass then decode/region split receives PA per
  segment; multi-segment partial completion stops at first faulting segment with no side effect.
- Fault no-side-effect: destination sentinel unchanged on translation/permission/firewall fault.
- Double-translation guard tests: legacy QEMU-translated master path bypasses SystemC SMMU; SystemC-owned
  stream not passed through QEMU SMMU.
- Regression: legacy 5 test binaries + QEMU 37/37 pass; Functional profile unchanged.
- Trace: fault/tlb trace has identity/addresses/counts only, no payload.

## Acceptance gate

- Bypass/translate/abort and permission tests pass; invalidations work; faults never reach memory.
- Concrete `## MMU-L1 ABI` implemented/tested verbatim: descriptor bit fields, 3-level 40-bit indexing,
  permissions/security/reserved-bit behavior, context/invalidation registers, walker direct-path window/policy;
  no ARM SMMUv3 compliance claimed.
- Canonical stages 2–4 order matches doc 20 §4.2–4.3 and Phase 3 hooks; no double translation; QWP-4
  pre-translated route status recorded; owner table per stream documented and tested.
- Phase 4 docs/traceability updated; Phase 5 entry: DRAM controller can use SMMU/fabric outputs.

## Risks / TBDs

- QEMU SMMUv3 POC ownership overlap (legacy masters 2/3); migration requires coordinated QEMU patch and
  qtests before SystemC SMMU can own those streams.
- Stage-2/substream/ARM-SMMUv3 descriptor/register compatibility and full SMMUv3 compliance are out of scope;
  this is the reduced non-SMMUv3 3-level model defined in `## MMU-L1 ABI`.
- Page-table memory backend is fixed to the direct walker route defined in `smmu-contract.md` (QEMU RAM via
  `QemuRamBackend` master0/direct or an explicit MemoryService target); page-walk timing is explicit in the
  fabric accounting (no hidden double timing).
