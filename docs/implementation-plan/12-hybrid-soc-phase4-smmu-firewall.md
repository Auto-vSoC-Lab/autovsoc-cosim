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

- **Canonical pipeline stages and ownership:** Phase 4 implements stages **2–4** and the **stage-6
  post-translation PA policy hook** of the single authoritative 9-stage pipeline in
  `20-hybrid-soc-integration-contracts.md` §4.2–4.3, in exact order:
  1 master identity/request validation (Phase 3) → **2 pre-translation firewall validation (Phase 4; IOVA/
  attributes only, no PA)** → **3 IOVA segmentation at 4 KiB boundaries (Phase 4 SystemMmu front-end)** →
  **4 SMMU translation and per-segment permissions (Phase 4 SystemMmu + PageTableWalker/TLB)** → 5 physical
  address decode (Phase 3) → **6 post-translation PA-region policy (Phase 4 hook; Phase 3 default ALLOW) +
  physical region/target boundary splitting (Phase 3)** → 7 burst/beat splitting (Phase 3) → 8 per-target
  queue/WRR/timing (Phase 3) → 9 target memory service + target-level policy (Phase 2/5). Phase 3 installs
  fixed hooks for stages 2–4 with default ALLOW/BYPASS and stage-6 PA-policy hook default ALLOW; Phase 4
  replaces them without reordering. A denial/fault at any stage never reaches memory/target (sentinel tests
  for each fault class).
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

### MMIO access-width contract for new SystemC groups (P0-1)

The legacy `RegTlmBridge` only accepts 4-byte transfers (`data_length == 4`) and legacy dev 1–6 ABI stays
unchanged. New SystemC IP groups (including the SMMU register block below) use **explicit 32-bit LOW/HIGH
register pairs**; no bridge-wide 64-bit mode is assumed:

- **Supported widths/alignment:** aligned 32-bit accesses at 4-byte boundaries on Remote-Port/SystemC
  register targets. Guest-visible aligned 64-bit accesses are translated by **QWP-1** into two aligned 32-bit
  Remote-Port transactions in ascending address order (LOW then HIGH) carrying the same 16-bit `requester_id`
  defined by doc 20 §1.1.2 (`CAP_BUSACCESS_EXT_REQUESTER_ID=5` negotiated in HELLO; QEMU derives from
  `MemTxAttrs.requester_id`/initiating vCPU; legacy v4.x without capability maps to requester 0). 8/16-bit or
  unaligned accesses are unsupported and return an explicit error/bus fault; legacy dev 1–6 behavior is
  unchanged.
- **Endianness/layout:** little-endian; each 64-bit register occupies an 8-byte-aligned slot with LOW at
  offset `O` (bits `[31:0]`) and HIGH at `O+4` (bits `[63:32]`); 64-bit value = `(HIGH << 32) | LOW`.
- **Writes/partial writes/atomicity/multi-CPU:** a 32-bit write updates only the addressed half immediately for
  ordinary configuration/status registers. Staging/snapshot state is **per `(requester_id, register)`**;
  QWP-1 serializes a 64-bit access's two transactions for the same requester, while different CPUs may
  interleave without mixing pairs. Registers explicitly marked **commit-on-HIGH** (here `SMMU_INV_CMD`): a LOW
  write stages the low half; the matching HIGH write atomically commits `{staged LOW, HIGH}` and triggers the
  side effect once; software using two 32-bit writes must use LOW→HIGH order. An incomplete LOW is discarded
  with no side effect on that requester's next register access or new LOW to the same register; HIGH without a
  matching staged LOW returns explicit `INCOMPLETE_PAIR` (no side effect; never consumes another requester's
  pair; never commits a stale LOW shadow). Reserved bits write-zero/ignore as specified; writing HIGH while a
  command is BUSY returns explicit busy/error status.
- **Reads:** a 32-bit LOW read returns the low half and latches the current HIGH half into a per-requester
  snapshot; the following HIGH read returns the latched snapshot, giving a coherent 64-bit guest load (split
  LOW→HIGH). Another requester cannot overwrite/tear this snapshot; a lone HIGH read returns current HIGH.
- **QEMU proxy compatibility:** QWP-1 generic proxy must support aligned 32-bit and 64-bit guest accesses with
  this split/ordering/requester_id/error behavior (including 64-bit SMMU MMIO access in Phase 5.5) and reject
  8/16-bit or unaligned accesses explicitly. Context records/page-table descriptors in guest RAM are normal
  64-bit little-endian memory, not MMIO.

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
- Fault reason encoding (stable 4-bit enum, reported in `SMMU_FAULT_INFO.reason`):
  `0=NONE`, `1=SMMU_DISABLED` (`SMMU_CTRL.ENABLE=0` or global disabled), `2=STREAM_DISABLED`
  (`MODE=ABORT`/context disabled), `3=UNMAPPED_STREAM` (no context / StreamID out of table),
  `4=DESCRIPTOR_INVALID` (V=0, wrong type, reserved non-zero, `W=1/R=0`, bad table alignment),
  `5=PERMISSION_DENIED` (leaf/context R/W/U/S/NS), `6=ADDRESS_SIZE` (IOVA/PA exceeds configured width),
  `7=WALKER_RANGE` (fetch outside permitted walker windows), `8=WALKER_TARGET_ERROR` (direct walker read
  error), `9=UNSUPPORTED` (access type/mode unsupported), `10=IOVA_RANGE_DENIED` (stage-2 pre-translation
  allowed IOVA range policy), `11=PA_REGION_DENIED` (stage-6 post-translation physical region/target
  permission policy); `12–15` reserved.
- PA for a segment = `(OA[39:12] << 12) | IOVA[11:0]`; the 4 KiB segment offset comes from the original
  IOVA.

### Context/StreamTable programming model

- **StreamID width (canonical):** `stream_id` is a **16-bit unsigned** value (`uint16_t`) everywhere:
  `DmaAttributes.stream_id`, `DmaMasterRegistry` stream entries, StreamTable record index,
  `SMMU_INV_CMD.stream_id` bits[31:16], fault records and `SMMU_FAULT_STREAM` bits[15:0]. The stream context
  table has at most 65536/64 = 1024 records, so a configured StreamID must satisfy
  `stream_id < STRTAB_BYTES/64`; any unconfigured/out-of-table 16-bit value (including 1024..65535) returns
  `UNMAPPED_STREAM` and is never truncated/aliased to a smaller ID.
- A memory-resident stream context table at `SMMU_STRTAB_BASE` (40-bit PA, 4 KiB aligned), `SMMU_STRTAB_BYTES`
  (multiple of 64, 64..65536 bytes; default 16 KiB = 256 records). Record index = 16-bit `stream_id` in range
  `0 .. (STRTAB_BYTES/64 - 1)`; out-of-range/unconfigured `stream_id` → `UNMAPPED_STREAM`.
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
  `R_PERM/W_PERM` and `SEC_ALLOWED`); `ABORT` denies all with explicit fault (`STREAM_DISABLED`).
- **Mandatory software programming sequence (guest CPU writes are not observed):** StreamTable records and
  page-table descriptors live in QEMU guest RAM; in `qemu_direct` mode CPU writes to guest RAM bypass SystemC
  and SystemC never snoops or auto-detects them. Software must perform this sequence before DMA:
  1. Write the context record and all page-table descriptors to guest RAM (normal little-endian memory).
  2. Execute `DSB SY` so those writes are visible in QEMU guest memory.
  3. Issue `SMMU_INV_CMD` (CONTEXT or RANGE as appropriate; `ALL` if global) through MMIO.
  4. Poll `SMMU_INV_STATUS.BUSY` until it clears with `ERROR=0` (on `ERROR`, fix and retry; do not start DMA).
  5. Start/program DMA only after step 4 completes.
  Missing step 2/3/4 can use stale TLB/context state; SystemC does not generate a fault merely because an
  unannounced guest write occurred—this is a software-driver contract, verified by tests.
- **`context_generation` exact semantics:** SystemC maintains a 32-bit per-StreamID `context_generation` and a
  32-bit global generation, both reset to 0 on SMMU reset and never incremented by CPU guest-RAM writes:
  - successful `SMMU_INV_CMD` `CONTEXT(stream_id)`: increments `context_generation[stream_id]` by 1 and
    removes/invalidates all TLB entries **and any decoded context cache entries** for that stream;
  - successful `SMMU_INV_CMD` `ALL`: increments the global generation by 1 and invalidates all TLB entries
    and all context cache entries (all per-stream entries considered stale); `stream_id` field must be zero;
  - successful `SMMU_INV_CMD` `RANGE(stream_id, IOVA, pages)`: removes TLB entries for that StreamID whose
    IOVA page falls in the range; it does **not** increment `context_generation` and does not invalidate
    context cache entries (range invalidation handles leaf page changes; use CONTEXT/ALL if the context
    record or broad mappings changed);
  - every TLB entry stores `{stream_id, iova_page, pa_page, permissions snapshot, global_generation,
    context_generation}`. Any optional decoded-context cache entry **must** carry the same global/context
    generation tags and be invalidated/ignored alongside TLB entries on `CONTEXT`/`ALL` invalidation; a
    stale context-cache hit is a contract violation (tested). At stage-4 lookup an entry is usable only if
    both its global and per-stream generation equal current values; otherwise discarded/missed and
    re-walked. After `INV_STATUS.BUSY` clears, no request entering stage 3/4 can hit a stale TLB/context
    entry; requests already past stage 4 may complete with previously translated mapping. A 32-bit
    generation wrap forces full TLB+context-cache invalidation to avoid aliasing stale tags.
- **MMIO programming registers** (SystemC SMMU block; custom, not ARM SMMUv3 ABI). Every register below is a
  **32-bit LOW/HIGH pair** per the access-width contract: logical 64-bit value bits [31:0] are LOW at the
  listed offset `O`, bits [63:32] are HIGH at `O+4`; all registers are 8-byte-aligned slots. Only LOW fields
  are defined unless noted; undefined/reserved HIGH bits are zero on read and write-ignored.

| Offset | Register | Fields / semantics (logical 64-bit value; LOW=bits[31:0], HIGH=bits[63:32]) |
|---:|---|---|
| 0x000 | `SMMU_CTRL` | LOW: bit0 `ENABLE`; bits[31:1] reserved zero. HIGH: reserved zero. **`ENABLE=0` behavior is explicit ABORT**: every request entering stage 3/4 faults with `SMMU_DISABLED` (no implicit BYPASS/identity, no memory access); context modes are not consulted while disabled. `ENABLE` toggling does not automatically invalidate TLB; software issues `ALL` invalidation on re-enable. |
| 0x008 | `SMMU_STRTAB_BASE` | LOW bits[31:0] / HIGH bits[7:0] = 40-bit table PA bits[39:0] (4 KiB aligned; low 12 bits must be zero); HIGH bits[63:40] reserved zero. |
| 0x010 | `SMMU_STRTAB_BYTES` | LOW bits[16:0] bytes (multiple of 64, 64..65536); other bits reserved zero. |
| 0x018 | `SMMU_INV_CMD` (write-only; commit on HIGH write) | LOW: bits[1:0] opcode (`01=ALL`, `10=CONTEXT(stream_id)`, `11=RANGE(stream_id, IOVA, pages)`, `00=invalid`); bits[15:2] reserved zero; bits[31:16] 16-bit `stream_id`. HIGH: reserved zero. For `ALL`, `stream_id` must be 0; for `CONTEXT`/`RANGE`, `stream_id` must be `< STRTAB_BYTES/64`. LOW write stages; HIGH write atomically commits and triggers one command (or explicit busy error). |
| 0x020 | `SMMU_INV_IOVA` | LOW bits[31:12]/HIGH bits[7:0] = 40-bit page-aligned IOVA start bits[39:12]; low 12 bits zero; reserved zero. Captured when `INV_CMD` commits (`RANGE`). |
| 0x028 | `SMMU_INV_PAGES` | LOW bits[20:0] page count for `RANGE` (1..1048576); other bits reserved zero. Captured when `INV_CMD` commits (`RANGE`). |
| 0x030 | `SMMU_INV_STATUS` (RO) | LOW: bit0 `BUSY`; bit1 `ERROR`; bits[7:2] reserved zero; bits[11:8] `ERROR_CODE` (`0=NONE`, `1=BAD_OPCODE`, `2=BAD_FIELD` (e.g. `ALL` nonzero stream/reserved non-zero), `3=UNKNOWN_STREAM`, `4=BAD_ALIGNMENT`, `5=RANGE_WRAP`, `6=BAD_PAGES`, `7=BUSY_COMMAND`, `8=INCOMPLETE_PAIR` (HIGH commit without staged LOW), `9..15` reserved); bits[31:12] reserved zero. HIGH: reserved zero. |
| 0x040 | `SMMU_FAULT_STATUS` | LOW: bit0 `FAULT_LATCHED` (W1C; clears global first-fault latch + global overflow/IRQ only, never per-requester snapshots), bit1 `IRQ` (level/status), bits[31:2] reserved zero; HIGH reserved zero. First-fault sticky: bit0 reads 1 while first fault record held. Reading LOW starts a per-requester snapshot epoch (see snapshot semantics below). |
| 0x048 | `SMMU_FAULT_INFO` | LOW: bits[3:0] `REASON` (enum above); bits[5:4] `ACCESS` (`00=READ`, `01=WRITE`, `10=EXECUTE`, `11=ATOMIC/OTHER`); bits[7:6] `PRIVILEGE` (`00=USER`, `01=PRIVILEGED`, `10/11=reserved`); bit8 `SECURE` (0 non-secure, 1 secure); bits[10:9] `MODE` (`00=BYPASS`, `01=TRANSLATE`, `10=ABORT`, `11=DISABLED`); bits[31:11] reserved zero. HIGH reserved zero. |
| 0x050 | `SMMU_FAULT_IOVA` | LOW bits[31:0]/HIGH bits[7:0] = 40-bit IOVA bits[39:0]; remaining bits reserved zero. |
| 0x058 | `SMMU_FAULT_PA` | LOW bits[31:0]/HIGH bits[7:0] = 40-bit PA bits[39:0] if available else 0; remaining bits reserved zero. |
| 0x060 | `SMMU_FAULT_STREAM` | LOW bits[15:0] = 16-bit StreamID; LOW bits[31:16] = 16-bit logical master ID; HIGH bits[63:32] = 32-bit `context_generation` at fault (global generation not stored). |
| 0x068 | `SMMU_FAULT_OVERFLOW` | LOW: bit0 `OVERFLOW` (sticky while latch occupied), bits[15:1] reserved zero, bits[31:16] `LATE_FAULT_COUNT` (saturating at 0xFFFF; counts additional faults while first-fault latch occupied); HIGH reserved zero. Global overflow state cleared by `FAULT_LATCHED` W1C; snapshot copy follows snapshot lifecycle below. |
| 0x070 | `SMMU_FAULT_SNAPSHOT` (RO) | LOW: bits[15:0] `SNAPSHOT_EPOCH` (per-requester 16-bit epoch; 0 = no snapshot yet; increments on each new snapshot, wraps modulo 2^16), bit16 `VALID` (1 while this requester has an active snapshot), bits[31:17] reserved zero; HIGH reserved zero. |
| 0x078 | `SMMU_FAULT_RELEASE` (WO) | LOW: bit0 `RELEASE` (write 1 clears only the calling requester's snapshot `VALID`, keeps epoch; no effect on global latch or other requesters); bits[31:1] reserved zero; HIGH reserved zero; reads return 0. |

- **Fault record snapshot semantics (P2, corrected lifecycle):** official policy is **first-fault sticky**.
  The first fault in deterministic pipeline order is latched (ties in the same model delta resolve by
  ascending transaction ID, then logical master ID/StreamID) and sets `FAULT_LATCHED`/`IRQ`; subsequent faults
  while latched increment `SMMU_FAULT_OVERFLOW.LATE_FAULT_COUNT`/set `OVERFLOW` and never overwrite the
  first-fault fields.
  - **Snapshot creation/epoch:** reading `SMMU_FAULT_STATUS` LOW or `SMMU_FAULT_INFO` LOW by requester R
    starts a **new snapshot epoch** for R: copies the current global record (`FAULT_INFO`, `FAULT_IOVA`,
    `FAULT_PA`, `FAULT_STREAM`, `FAULT_OVERFLOW` including late count/overflow) into R's snapshot, sets
    `SNAPSHOT.VALID=1` and increments `SNAPSHOT_EPOCH`. It replaces only R's previous snapshot; other
    requesters' snapshots are untouched. While R's `VALID=1`, reads of all those fault registers/HIGH halves
    by R return R's snapshot, so concurrent masters cannot tear a record across CPU reads. If R has no valid
    snapshot, reads of other fault fields return current global values (not a coherence guarantee; software
    must trigger via STATUS/INFO LOW first).
  - **W1C scoping:** W1C to `SMMU_FAULT_STATUS.FAULT_LATCHED` clears **only the global first-fault latch,
    global overflow/late-count state, and IRQ**, allowing the next fault to latch; it **never clears any
    per-requester snapshot** already issued. A new fault after W1C creates a new global record without
    overwriting snapshots that other CPUs are still reading.
  - **Release/lifetime:** R's snapshot remains valid until R writes `SMMU_FAULT_RELEASE.RELEASE=1` (clears
    only R's `VALID`), R starts a new snapshot epoch with a new LOW STATUS/INFO read, or reset. Release does
    not affect other requesters or the global latch. Snapshots are per `requester_id` (transport definition
    doc 20 §1.1.2; legacy default 0 has one shared snapshot). Test scenario: CPU0 snapshots fault A → CPU1
    W1C → fault B latches → CPU0 reads remaining IOVA/PA/STREAM/OVERFLOW from A without tearing → CPU0
    releases → next CPU0 snapshot sees B; reset clears latch, overflow and all snapshots.
- **RANGE invalidation size limit (P2):** `SMMU_INV_PAGES` max `1,048,576` pages × 4 KiB = **4 GiB per RANGE
  command**, while IOVA space is 40-bit (1 TiB). A single RANGE command cannot invalidate the whole 40-bit
  space; software must split larger regions into multiple RANGE commands (each ≤4 GiB and not wrapping
  40-bit; larger count returns `BAD_PAGES`, wrap returns `RANGE_WRAP`). `ALL` remains the full-space
  invalidation. Tests cover a >4 GiB range split into multiple commands and rejection of an over-limit
  single command.

- **Invalidation command error/completion semantics:** an `INV_CMD` commit is accepted only when `BUSY=0`;
  while `BUSY=1`, another commit is rejected and sets `ERROR=1`, `ERROR_CODE=BUSY_COMMAND` (no queue/partial
  command). A HIGH commit without a matching per-requester staged LOW returns `INCOMPLETE_PAIR` with no side
  effect. Validation is atomic before any side effect: invalid opcode/fields/alignment/unknown stream/range
  wrap/pages → `ERROR=1` with the specific `ERROR_CODE`, `BUSY=0`, and **no** TLB/context-cache/generation
  change. A valid
  command clears `ERROR/ERROR_CODE`, sets `BUSY=1`, performs the invalidation/generation update, then clears
  `BUSY=0` at the completion boundary (readable through the MMIO pair contract; software polls until
  `BUSY=0`; a poll loop must not write `INV_CMD` again while busy). `INV_STATUS` is read-only; the next
  accepted command or reset clears an old error. `CONTEXT`/`ALL` update generations as defined above; `RANGE`
  covers `[IOVA, IOVA + pages*4 KiB)` at page granularity and rejects any end > 40-bit or >1048576 pages with
  `RANGE_WRAP`/`BAD_PAGES`.
- **Invalidation ordering:** after `INV_STATUS.BUSY` clears with `ERROR=0`, `INV_CMD` takes effect for every
  request entering stage 3/4; requests already past stage 4 may complete with the old translation. Reset
  clears TLB/transient state, generations and fault latch; configured contexts/registers remain unless
  reset-domain policy explicitly clears them (document per reset domain).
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
- Stream table/context: 16-bit StreamID, enable, mode (BYPASS/TRANSLATE/ABORT), translation table base,
  address widths, allowed security state, R/W permissions, fault IRQ enable, context generation (no substream
  support in the reduced model).
- Translation: descriptor fetch through a defined memory interface; valid/invalid descriptor, permission denial,
  address-size violation, unmapped stream distinct faults; TLB tagged by StreamID/context generation/input page;
  any optional context cache tagged by the same global/context generation and invalidated together with TLB
  on `CONTEXT`/`ALL`; context-wide + range invalidation (RANGE max 4 GiB per command; split larger ranges);
  deterministic TLB/page-walk/fault; reset clears transient TLB/context-cache state, retained config explicit.
- Quiesce/drain: `SMMU_INV_CMD` never cancels/drains in-flight DMA; mapping change/reclamation requires stop
  new requests, wait for `DmaFabric` per-master outstanding=0/drain, then update records + `DSB SY` +
  invalidate + poll completion before restart/reuse (doc 20 §4.3, doc 11).
- Pipeline placement and firewall policy separation (canonical 9-stage order per doc 20 §4.2–4.3):
  - **Stage 2 pre-translation firewall (IOVA/attributes only, no PA):** check master identity, StreamID,
    security state, privilege level, access type (read/write; execute/atomic unsupported), and configured
    allowed IOVA ranges. Denial → explicit `IOVA_RANGE_DENIED`/`PERMISSION_DENIED`/`UNSUPPORTED` fault, no
    target side effect. Must not apply any physical-address policy (no PA exists yet).
  - **Stage 3 IOVA 4 KiB segmentation (SystemMmu)** and **stage 4 translation/per-segment permissions**
    (SystemMmu/PageTableWalker/TLB) as defined below/above.
  - **Stage 6 post-translation PA-region policy + DmaFabric boundary split:** only after stage-5 PA decode,
    check PA against physical region/target permissions (read/write/security/domain/owner; denial →
    `PA_REGION_DENIED`, no target side effect), then split at region/target boundaries. Phase 3 splits at
    boundaries with a default-ALLOW PA-policy hook; Phase 4 replaces that hook.
  - **Stage 9 target-level policy:** MemoryService target enforces memory-specific access policy (range/
    read-only/backend/security attributes) in addition to stages 2/6.
  - No request reaches memory after a firewall, translation or permission failure; no PA policy runs before
    stage 5 produces a PA.
- Fault record: StreamID, logical master, IOVA, PA if available, access type, security, reason, transaction
  ID/context generation; **first-fault sticky**; later faults increment `SMMU_FAULT_OVERFLOW.LATE_FAULT_COUNT`/
  `OVERFLOW` without overwriting first-fault fields; reading `FAULT_STATUS`/`FAULT_INFO` LOW starts a
  per-requester snapshot epoch copying all fault fields including `FAULT_OVERFLOW`; W1C clears only global
  latch/overflow/IRQ and never active per-requester snapshots; explicit `FAULT_RELEASE` or new snapshot epoch
  releases that requester's snapshot; fault prevents target side effects (destination sentinel tests).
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
include/smmu/context_cache.h       src/smmu/context_cache.cpp   # optional; same generation invalidation as TLB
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

1. Define StreamTable/context records + MMIO registers exactly per `## MMU-L1 ABI` including the 32-bit
   LOW/HIGH multi-requester/incomplete-pair contract, ENABLE=0 explicit ABORT, exact
   FAULT_INFO/FAULT_STREAM/FAULT_OVERFLOW/INV_STATUS layouts, and 16-bit StreamID; bind to
   `DmaMasterRegistry` stream IDs (never legacy QEMU master ID as StreamID).
2. Implement descriptor encode/decode/validate bit fields, 3-level walk, reserved/alignment/width checks,
   and `PageTableWalker` over its dedicated direct path with exact permitted windows/policy (no
   SMMU/firewall recursion); write `smmu-contract.md` from the normative ABI section.
3. Implement BYPASS/ABORT/TRANSLATE + context/leaf permissions, first-fault-sticky fault queue/latch/IRQ with
   coherent per-requester snapshot epoch/release (`SMMU_FAULT_SNAPSHOT`/`SMMU_FAULT_RELEASE`),
   `FAULT_OVERFLOW` late-count/overflow included in snapshot, W1C scoped to global latch/overflow only, fault
   reason encoding including `SMMU_DISABLED`/`IOVA_RANGE_DENIED`/`PA_REGION_DENIED`.
4. Implement stage 3 IOVA 4 KiB pre-split and stage 4 per-segment translation/permissions; stage 5–7 remain
   Phase 3 decode/region-split/burst-split; TLB **and context cache** global/per-stream generation tags,
   mandatory software sequence semantics (no CPU-write snooping), ALL/CONTEXT/RANGE invalidation (RANGE max
   4 GiB per command, software splits larger ranges) with exact BUSY/ERROR/ERROR_CODE semantics including
   `INCOMPLETE_PAIR`, address-size checks, explicit `T_page_walk_ns` accounting; quiesce/drain semantics for
   mapping change/reclamation.
5. Insert pre-translation firewall (stage 2), SMMU (stages 3–4), and post-translation PA policy hook (stage 6)
   into fixed fabric hook points; no PA policy before stage-5 decode; target-level memory policy stays in
   stage 9; enforce fault-before-side-effect; verify stage-order tests.
6. Add fault counters/IRQ routing and trace events; document QEMU vs SystemC owner per stream/path and
   QWP-4 status.
7. Tests for all fault classes, 32-bit/64-bit guest MMIO access semantics, concrete descriptor bit-field/
   reserved/endian cases, guest programming sequence/generation/invalidation, multi-page/non-contiguous
   translation, region-crossing PA, firewall pre/post/target policy, walker window/policy violations, and
   negative no-side-effect cases.

## Tests

- `test_smmu`: bypass passes identity; translate maps IOVA→PA via the 3-level walk; abort denies; unconfigured
  stream/out-of-table 16-bit StreamID fault (never truncates to valid index); wrong StreamID/context denied;
  R/W/U/S/NS/context permission matrix; descriptor bit-field/little-endian/reserved-bit/wrong-type/`W=1/R=0`/
  alignment validation; 40-bit IOVA index bits `[39:30]/[29:21]/[20:12]` and non-contiguous PFNs; 4 KiB page
  boundaries; multi-page IOVA span translated per segment; translated PA range crossing two physical regions
  splits at region boundary; address-size violations > configured width; invalid/unmapped/walker-range fault
  reasons; **walker permitted window checks** (STRTAB/WALKER_BASE+SIZE, 8-byte alignment, read-only/
  no-untranslated/peripheral reject); **32-bit LOW/HIGH MMIO pair tests** (LOW write stages, HIGH commits,
  little-endian, snapshot read, partial-half write, HIGH-without-LOW `INCOMPLETE_PAIR` error, unaligned/8/16-bit
  reject) and **64-bit
  guest-access split tests** through mock/QWP-1 proxy; **SMMU_CTRL.ENABLE=0** explicit ABORT + `SMMU_DISABLED`
  (no implicit BYPASS); exact `FAULT_INFO`/`FAULT_STREAM` bit layouts incl. context_generation; **mandatory
  programming sequence** tests (write records→DSB SY→INV_CMD→poll INV_STATUS→DMA; no CPU-write auto-observation,
  stale TLB rejected only after invalidation); `INV_STATUS` BUSY/ERROR/ERROR_CODE cases (BAD_OPCODE, BAD_FIELD,
  UNKNOWN_STREAM, BAD_ALIGNMENT, RANGE_WRAP, BAD_PAGES, BUSY_COMMAND) and no partial side effect; ALL/CONTEXT/
  RANGE invalidation/generation semantics; walker direct route observed (no recursive SMMU/firewall entry);
  reset clears TLB/context cache/generations/fault latch, retains configured contexts; fault IRQ latch/W1C or
  poll status.
- Concurrency/fault snapshot tests: two requester IDs interleaving SMMU LOW/HIGH pairs do not mix; incomplete
  LOW then another register/discard leaves no side effect; HIGH without LOW returns `INCOMPLETE_PAIR` (no
  side effect, no other requester's staging consumed); per-requester snapshot isolation; simultaneous faults
  from multiple masters keep first-fault sticky, increment `LATE_FAULT_COUNT`/`OVERFLOW` without tearing
  `FAULT_INFO/IOVA/PA/STREAM/OVERFLOW`, same-delta tie-break deterministic; read LOW snapshot gives coherent
  record across all fault registers including overflow snapshot; **W1C scoping test:** CPU0 snapshots fault A
  → CPU1 W1C clears global latch/overflow/IRQ only → new fault B latches → CPU0 reads remaining
  IOVA/PA/STREAM/OVERFLOW from snapshot A without tearing; CPU0 release (or new LOW snapshot epoch) then sees
  B; CPU1 release does not affect CPU0; reset clears latch/overflow/all snapshots; snapshot epoch increments
  on each new per-requester snapshot.
- Context-cache invalidation tests (if cache present): modify context record + `CONTEXT` invalidation
  invalidates context cache along with TLB; `ALL` invalidates all; `RANGE` does not invalidate context cache;
  stale context-cache hit is impossible after `INV_STATUS.BUSY` clear; generation wrap flushes both.
- Range-limit/quiesce tests: `RANGE` >4 GiB split into multiple commands invalidates full intended IOVA span;
  single command >1,048,576 pages returns `BAD_PAGES` with no partial invalidation; `RANGE` crossing 40-bit
  returns `RANGE_WRAP`; in-flight old mapping may complete old PA while new requests after drain+invalidation
  use new PA; reclaimed buffer sentinel unchanged after drain.
- Firewall policy separation tests: stage-2 pre-translation IOVA-range/security/privilege/access checks never
  use a PA; stage-6 post-translation PA region/target permission denial with `PA_REGION_DENIED` and unchanged
  sentinel; stage-9 target-specific policy denial (read-only/range/backend) with no side effect; no pre-stage
  policy accidentally applied to PA.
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
  no ARM SMMUv3 compliance claimed. All P1-1 register fields and P0-3 sequence/generation/StreamID rules
  tested, including 32-bit LOW/HIGH and 64-bit guest MMIO access (QWP-1), SMMU_CTRL.ENABLE=0 explicit ABORT,
  exact FAULT_INFO/FAULT_STREAM layouts, INV_STATUS error/completion semantics, and mandatory guest sequence.
- Firewall policy separation (P0-2) tested: pre-translation stage 2 uses IOVA/attributes only; post-translation
  stage 6 `PostTranslationPolicy` checks PA region/target policy after decode; stage 9 target memory policy;
  no PA policy before PA.
- P2 hardening tested: first-fault sticky fault snapshot/overflow with corrected lifecycle (W1C clears only
  global latch/overflow/IRQ and preserves active per-requester snapshots; snapshot epoch/release; snapshot
  includes `FAULT_OVERFLOW`; concurrent CPU0 snapshot + CPU1 W1C + new fault test); RANGE max 4 GiB per
  command with multi-command splitting; context cache invalidated together with TLB on `CONTEXT`/`ALL`;
  quiesce/drain before mapping change/reclamation; LOW/HIGH multi-requester/incomplete-pair isolation.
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
