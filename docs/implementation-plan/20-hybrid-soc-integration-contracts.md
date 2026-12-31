# Hybrid SoC integration contracts and revised architecture diagrams

Status: revised architecture plan for review (2026-12-31); no source code changes
Supplements: `07-hybrid-soc-overview.md`..`19-hybrid-soc-phase11-verification.md`
Controlling spec: `promts/autovsoc_hybrid_soc_hw_spec_v1.0.md`

This document resolves the plan-review P0/P1 architecture items: QEMU↔SystemC integration contract,
memory ownership/accessibility, DMA/SMMU routing ownership, time synchronization feasibility, address-map
manifest consistency and revised phase dependencies.

## 1. QEMU ↔ SystemC integration contract (future IPs)

Current baseline (verified in source): Remote-Port v4.x; legacy proxy device IDs 1–6 (HSM, TRNG, SecDebug,
BootCtrl, ISP, LDC); memory device 20; control/reset device 90; IRQ wires device 500 with 8 lines 0..7.
New SystemC IPs are **not** automatically guest-accessible. The current bridge must be extended only through a
manifest-driven contract; no ad-hoc per-IP proxy additions.

### 1.1 Generic MMIO proxy/device registration

- Define a versioned `QemuProxyManifest` (source of truth, generated/checked in; see §6):
  entry = `{group_id, name, rp_device_id, mmio_base, mmio_size, owner, irq_aggregator_id, reset_domain,
  qtest_group}`.
- QEMU machine instantiates the generic `autovsoc-rport-proxy` for each manifest entry (same device type,
  configurable `dev-id`, `addr-base`, `size`; no per-IP QEMU class). Large IP groups may use one grouped
  window (e.g. system-control group / media group) with SystemC-side subregion decode; do not require 20–30
  separate QEMU MemoryRegions. This QEMU-side registration is implemented by **QWP-1** (§1.7); Phase 1 only
  defines, validates and dumps the manifest contract.
- SystemC side binds one `RegTlmBridge`/address-decoder per manifest entry to the group/register target;
  `SocAddressMap` and `DeviceRegistry` validate one owner per aperture.
- Legacy entries 1–6/20/90/500 remain exactly as today; new entries must not alias legacy windows.

### 1.2 Remote-Port device ID allocation

- Reserved forever: 1–6 legacy proxies, 20 memory, 90 control, 500 legacy IRQ wires.
- New SystemC device/group IDs allocated from a contiguous manifest range, e.g. 100–199 (group proxies),
  200–299 (control/IRQ aggregators), 300–399 reserved; allocation is manifest-controlled, unique, and never
  reused for a different device. No dynamic IDs at runtime.
- Device ID is separate from QEMU `master_id` and StreamID; never reuse a device ID as a master ID.

### 1.3 MMIO aperture mapping

- Single versioned manifest `configs/soc_address_map.json` defines base/size/owner/kind/access fields for every
  region. Chosen method: a deterministic generator (`tools/socmap_gen.py`) produces **both**
  `include/infrastructure/soc_address_map_generated.h` for SystemC and the QEMU fork header
  `include/hw/arm/autovsoc/autovsoc-v1-map.h` (committed by QWP-1) from this one manifest; neither build
  parses a duplicate table. Exact schema/generator/version/CI rules are in §6. CI consistency test regenerates
  and diffs checked-in headers and compares against QEMU `autovsoc-v1.h` baseline constants and legacy
  `DeviceMap`.
- Existing QEMU bases win until an explicit coordinated migration (spec §7 conflicts recorded in
  `07-hybrid-soc-overview.md` §4). New windows must be chosen from free ranges in the actual map; resolved
  conflicts are listed in the manifest change log.

### 1.4 Interrupt aggregation / wire expansion

- Legacy wires device 500 lines 0..7 remain unchanged (HSM done/err/alert, TRNG, SecDebug, BootCtrl, ISP, LDC).
- New IPs use an `IrqRouter`/`IrqAggregator` source registry (source_id, target domain, vector, level/edge,
  latch/W1C, reset, security routing) — not ad-hoc wires.
- Proposed QEMU contract: add a **new generic wires device instance** (manifest-allocated device ID, e.g.
  200-range; 32 lines default, manifest-configurable up to hard cap) whose lines QEMU machine maps to AP GIC
  SPIs / Safety GIC SPIs / SCP/Security NVIC inputs per manifest entry. SystemC `IrqRouter` drives aggregated
  per-IP sources onto those lines; each IP retains its own MMIO IRQ status/enable/W1C for cause identification.
- If QEMU wire expansion is not approved, new IPs remain MMIO-pollable/test-only; do not claim guest IRQ
  delivery. The new wires device/QEMU mapping is separate **QWP-2** in the QEMU fork (§1.7), with its own
  qtest gate; no Phase 0/1 QEMU source edit.
- IRQ source IDs/vectors validated unique; no duplicate GIC owner per CPU domain (QEMU GIC remains owner until
  a validated SystemC GIC profile exists).

### 1.5 SystemC → QEMU CPU reset/release and power control

- Current device 90 direction is QEMU→SystemC reset notification only; SystemC has no channel to reset/release
  a QEMU CPU. Define a separate control contract (manifest-allocated control device, e.g. 201; request/reply
  with domain_id, action `RESET_ASSERT/RELEASE`, `HALT`, `STOP`, `DEBUG_SNAPSHOT`, `POWER_STATE_REQUEST`,
  result status).
- QEMU backend implements validation (known domain, legal state transition) and executes CPU reset/release
  through QEMU reset/CPU APIs; unsupported actions return explicit error. Phase 1 defines the SystemC-side
  interface and returns `UNSUPPORTED` until the QEMU control endpoint is implemented by separate QEMU
  integration work package **QWP-3** (§1.7); no fake CPU control.
- The QEMU control endpoint is implemented in the QEMU fork repository under QWP-3, not as a Phase 0/1 cosim
  source change and not as an implicit assumption of the existing bridge.

### 1.6 QEMU qtest strategy for new SystemC device groups

- For each manifest `qtest_group`, add a qtest that: boots QEMU machine, reads ID/version through proxy,
  performs MMIO read/write, checks IRQ routing/status/W1C, exercises reset and one negative/error path.
- Tests run with fresh `AUTOVSOC_SC_BIN` and exact QEMU build; no phase gate without its group qtest.
- Legacy group qtests stay unchanged; manifest consistency test is a CI gate.

### 1.7 QEMU integration work package (QWP) — separate from Phase 0/1 cosim work

**Boundary:** Phase 0 and Phase 1 in the cosim repository (`autovsoc-cosim`) make **no edits to QEMU source**.
Phase 0 is feasibility/evidence/rebuild; Phase 1 is the SystemC-side manifest, registries, contracts and tests
(returning explicit `UNSUPPORTED` for absent endpoints). Actual QEMU machine/device changes are a separate
**QEMU Integration Work Package (QWP)** executed in the QEMU fork repository, with its own commits, build and
qtests. This resolves the previous Phase 0/QEMU source-change contradiction.

**Repository/build/dependency facts:**
- QEMU repository: `/home/duoq/autovsoc-src`, branch `feature/autovsoc-v1`, baseline HEAD
  `2187f4bf45a9c68fbcbe7d5dbbf827d96d5758b4` (the Phase 0 rebuild target); QEMU build directory
  `/home/duoq/autovsoc-build`; existing qtests `tests/qtest/autovsoc-v1-test.c` (new QWP qtests added there
  or a sibling qtest file, run through the QEMU qtest harness with fresh `AUTOVSOC_SC_BIN`).
- QWP depends on the frozen contracts/schemas produced by Phase 0/1 (manifest schema, address-map generator,
  IRQ/control wire contracts). QWP development may start in parallel with Phase 1 once Phase 0 acceptance
  freezes the schema/contracts, but must align to the Phase 1 generated manifest header and pass its qtest
  before its feature gate is enabled.
- Each QWP change is a normal QEMU-fork commit (or small series) with its own qtests, recorded by exact commit
  hash in the cosim release manifest. No QWP change may alter legacy ABI/device IDs 1–6/20/90/500, legacy
  windows, or existing 37 qtests.

| QWP | Expected QEMU-side code changes | Required qtest evidence | Gate: when it must pass |
|---|---|---|---|
| **QWP-1 Generic manifest-driven MMIO proxy groups** | Make `autovsoc-rport-proxy` configurable (`dev-id`, `addr-base`, `size`) and register QEMU machine regions/groups from the generated address-map/ip-manifest header (`hw/arm/autovsoc-v1.c`, `hw/arm/autovsoc/*.c`, `hw/misc/autovsoc-rport-proxy.c`, headers under `include/hw/arm/autovsoc/`). No per-IP QEMU class. | Boot machine + generic group: read ID/version, MMIO read/write, reset, one invalid/error path, region collision rejection; legacy qtests unchanged. | Before **any new SystemC device group** (manifest group ID) is claimed guest-visible. Legacy dev 1–6 remain usable without QWP-1. |
| **QWP-2 Generic IRQ wires / aggregator expansion** | Add manifest-allocated generic wires device (e.g. ID 200-range, 32 lines default, hard cap) and machine mapping of its lines to AP GIC SPIs / Safety GIC SPIs / SCP+Security NVIC inputs. | IRQ route matrix per domain, line status/W1C/reset, out-of-range/duplicate line rejection, legacy dev 500 8-wire qtests unchanged. | Before any new IRQ source/wire beyond legacy dev 500 lines 0..7 is claimed guest-deliverable. |
| **QWP-3 SystemC→QEMU CPU reset/release/power control endpoint** | Add control device/reply handler for domain-scoped `RESET_ASSERT/RELEASE`, `HALT`, `STOP`, `DEBUG_SNAPSHOT`, `POWER_STATE_REQUEST`; validate domain/action/legal transition; invoke QEMU CPU/reset/power APIs; explicit error for unsupported actions. | RESET assert/release + CPU reset vector/restart, HALT/STOP behavior, illegal domain/transition errors, unsupported action error, legacy dev 90 unchanged. | Before SystemC controls QEMU CPU reset/release/power. Legacy dev 90 reset remains the working path until QWP-3 passes; Phase 1/SystemC returns `UNSUPPORTED`. |
| **QWP-4 Pre-translated/direct DMA route (decision D3)** | Validate/implement the approved route for SystemC fabric/SMMU masters to QEMU RAM: either prove `master_id=0` direct to `address_space_memory` or add a manifest master route; ensure no QEMU DMA-fabric arbitration or QEMU SMMU translation occurs for this route. | SystemC DMA through QemuRamBackend/RemoteMemory dev20 reaches QEMU guest RAM with expected bytes; QEMU DMA fabric/SMMU counters/StreamID show no double translation/arbitration; error-path test. | Before migrated ISP/LDC/SIP or any new SystemC fabric/SMMU master commits to QEMU RAM (Phase 3 migration and Phase 5.5). Option A requires QEMU source proof (source inspection may suffice if no code change is needed) and a qtest; option B requires a QEMU code change + qtest. |

**Activation rule:** a guest-visible feature is enabled only when its corresponding QWP qtest passes with the
exact QEMU commit recorded in `AUTOVSOC_SC_BIN`/run manifest. If a QWP is not merged/tested, the feature stays
hardware-local/test-only or returns explicit `UNSUPPORTED`; never silently enable it based on manifest
presence. QWP-5 (CPU-visible SystemC memory proxy for new SystemC SRAMs) is explicitly deferred and is not
required for Phase 0/1/5.5; it follows the same repository/qtest/gate rules if later approved.

**Phase 5.5 mapping:** the slice may use legacy dev 1–6/20/90/500 paths; if it uses a new proxy group, new IRQ
wires, new CPU control, or a SystemC-fabric/SMMU DMA path, the corresponding QWP(s) must pass first. In
particular the migrated ISP/LDC/SMMU slice path requires QWP-4 before the gate can pass.

## 2. Revised architecture overview and ownership diagram

```text
+--------------------------- QEMU process ----------------------------+
| CPU domains (one process, TCG):                                      |
|   APP 2x cortex-a720ae + GICv3    SAIL 2x cortex-r52 + GICv3         |
|   SCP 1x cortex-m85 + NVIC        SEC  1x cortex-m85 + NVIC         |
| QEMU-native devices (current owner):                                 |
|   RAM/ROM backing, sysctrl, mailbox, OTP, PL080, CAN/ETH/I2C/SPI,    |
|   GPIO/timers/WDT, QEMU CSI/DPU, DMA fabric, SMMUv3 POC, GPEX PCIe   |
+----------------------------------------------------------------------+
          | Remote-Port v4.x Unix socket (transport only)              |
          |  dev1-6 legacy MMIO proxies (HSM/TRNG/SecDebug/BootCtrl/   |
          |  ISP/LDC), dev20 memory, dev90 ctrl, dev500 legacy IRQ;    |
          |  manifest-allocated future group proxies/control/IRQ wires |
+------------------------- SystemC process ---------------------------+
| Adapter: RegTlmBridge/CtrlBridge/RemoteMemory/RemoteOtp/IrqRouter   |
| Async bridge/aggregator: generic proxy groups, IRQ aggregator,      |
|   SystemC->QEMU control client (unsupported until QEMU endpoint)    |
| Platform: SocConfig, SocAddressMap, DeviceRegistry, DmaMasterRegistry|
|   Clock/Reset/Power/Irq registries, ProcessorDomain manifest        |
| Fabrics: MemoryService (QemuRamBackend / SparseMemory / SRAM / ROM)  |
|   Single DMA pipeline (§4.3):                                        |
|   1 master/request validate -> 2 firewall -> 3 IOVA 4KiB segment ->  |
|   4 SMMU translate/per-segment perms -> 5 PA decode -> 6 PA          |
|   region/target split -> 7 burst/beat split -> 8 queue/WRR ->        |
|   9 memory target (DRAM timing front-end/SRAM/QemuRamBackend)       |
| IP subsystems: ISP/LDC/SIP (existing + migrated), video/camera,     |
|   NPU, display/media, security/OTP candidates, SAIL/SCP HW, HSIO,   |
|   peripherals, system DMAC/MHU/timestamp                            |
+----------------------------------------------------------------------+
```

Ownership rule: one authoritative owner per state; bridge contains no hardware state. QEMU-owned devices
remain QEMU until a coordinated owner transfer removes the QEMU implementation/window or uses a non-conflicting
test aperture. SystemC-owned IPs never keep shadow copies of QEMU state.

## 3. Memory ownership and accessibility matrix

Every region must define `storage_owner`, `cpu_access`, `dma_access`, `backend`, `security_policy`,
`reset_policy`, `mapping_owner`. CPU-visible shared SRAM, hardware-local SRAM, TCM, Boot ROM and DRAM are
distinct classes; not every SRAM must be CPU-visible.

| Region (current/planned) | Storage owner | CPU access (qemu_direct) | SystemC DMA access | Backend / policy | Reset / retention | Mapping owner |
|---|---|---|---|---|---|---|
| DRAM `0x8000_0000` (QEMU default 1 GiB) | QEMU RAM | Direct QEMU TCG | `QemuRamBackend`/RemoteMemory dev20; master route per §4 | Non-coherent; security per stream/firewall | Preserve bytes on reset; controller state resets | QEMU machine + manifest; config must equal actual RAM size (serialized via `-m` or manifest; no silent 512 MiB vs 1 GiB mismatch) |
| Boot ROM `0x0000_0000` 512 KiB | QEMU ROM (authoritative image) | Direct QEMU | Read via QemuRamBackend policy; no duplicate image | Read-only/executable | Persistent | QEMU machine + manifest; `BootRomTarget` is only an adapter view over the same backing (or SystemC-only test target with distinct address, clearly labelled) |
| APP SRAM `0x0100_0000` 4 MiB | QEMU RAM | Direct QEMU (domain view) | QemuRamBackend if permitted | Domain/security policy | Per APP reset policy | QEMU machine + manifest |
| Safety SRAM `0x0200_0000` 2 MiB | QEMU RAM | Direct QEMU (safety view) | QemuRamBackend if permitted | Safety isolation | Per SAIL reset | QEMU machine + manifest |
| SCP SRAM `0x0300_0000` 1 MiB | QEMU RAM | Direct QEMU (SCP view) | QemuRamBackend if permitted | Domain policy | Per SCP reset | QEMU machine + manifest |
| SEC SRAM `0x0400_0000` 1 MiB / SEC ROM `0x0420_0000` | QEMU RAM/ROM | SEC view only; APP denied | QemuRamBackend if policy allows | Secure policy | Security reset zeroizes keys, SRAM policy explicit | QEMU machine + manifest |
| New SystemC System/Video/NPU/Display/Security/SAIL/SCP SRAMs | SystemC SparseMemory/SramTarget | **Not CPU-visible by default**; requires explicit QEMU memory proxy/mapping (coordinated QEMU change) or IP MMIO access | SystemC DMA via fabric/SMMU | Owner/access policy configured | Reset/retention policy per domain | Phase 1 manifest; free ranges only (no GPEX ECAM/proposed-map overlap) |
| Hardware-local SRAM (NPU/ISP/Video/Display) | SystemC | Via owning IP registers/DMA or explicit proxy window if later added | SystemC DMA | Local/owner policy | Per IP reset; retention explicit | Manifest + IP owner |
| TCM (M85 64+64 KiB target) | Choose QEMU-owned for Phase 0/1 (current flat SRAM gap); SystemC TCM only if QEMU gives up ownership | CPU-local QEMU path | DMA policy explicit | CPU-local; no shared DMA unless configured | Per domain reset | Migration owner decision before Phase 9; one owner only |
| DMA-only/test-only regions | SystemC | No CPU path (explicitly denied) | SystemC DMA | Test/DMA policy | Explicit | Manifest; labelled non-CPU-visible |

Rules: Boot ROM has one authoritative image (no independent second copy); DRAM has one backing owner
(`QemuRamBackend` is a view, not a copy); every CPU-visible SystemC region needs an explicit mapping/bridge
contract and QEMU test before claiming guest visibility; `MemoryService` returns defined `UNMAPPED`/`DENIED`
for non-CPU-visible accesses.

## 4. DMA routing and SMMU ownership diagrams

### 4.1 Paths and ownership

| Path | Fabric owner | SMMU owner | QEMU Remote-Port master route | Notes |
|---|---|---|---|---|
| Legacy ISP/LDC before migration | QEMU `autovsoc-dma-fabric` | QEMU `arm-smmuv3` POC | 2/3 (unchanged) | Existing ABI/tests; SystemC has no fabric |
| Migrated ISP/LDC through SystemC fabric | SystemC `DmaFabric` | SystemC `SystemMmu` (or explicit BYPASS) | **Pre-translated route required**: option A `master_id=0` direct to `address_space_memory` (prove by QEMU source + qtest); option B new manifest master route (QWP-4 code + qtest); never 2/3 (would double fabric/SMMU) | Decision D3 feasibility recorded in Phase 0 (read-only source analysis); QWP-4 must pass before Phase 3 migration/Phase 5.5 |
| New NPU/GPU/DPU/Codec/camera masters | SystemC `DmaFabric` | SystemC `SystemMmu`/BYPASS | Pre-translated/direct route (same contract as migrated) | New logical master IDs/StreamIDs; no QEMU translation |
| CPU direct load/store/fetch | QEMU TCG memory path | QEMU CPU MMU | N/A | Bypasses SystemC fabric; `qemu_direct` documented |
| QEMU-native un-migrated masters (CSI/DPU/etc. while QEMU-owned) | QEMU | QEMU | QEMU internal | No SystemC ownership until owner transfer |
| SMMU page-table walker | N/A | SystemC SMMU walker | Dedicated direct memory path (bypass SMMU/firewall recursion): QemuRamBackend master0 or MemoryService target | Walker never re-enters SMMU/firewall |

Rule: one authoritative fabric and one authoritative SMMU per transaction path; no double arbitration/timing/
translation. QEMU master IDs 0/2/3 remain legacy routing keys; new `logical_master_id`/`stream_id` are separate
namespaces. A new/verified pre-translated QEMU route (or validated master 0) is required before any SystemC-
fabric/SMMU path can commit to QEMU RAM; this is an explicit Phase 0/1 architecture gate, not assumed.

### 4.2 Diagrams

**Authoritative SystemC DMA transaction flow** (the same order is used in Phase 3, Phase 4 and doc 12):

```text
SystemC IP (DmaInitiator)
  -> [1] Master identity + request validation            (DmaFabric ingress + DmaMasterRegistry)
  -> [2] Security/firewall validation                    (Firewall, Phase 4)
  -> [3] IOVA segmentation at 4 KiB boundaries           (SystemMmu front-end, Phase 4)
  -> [4] SMMU translation + per-segment permissions      (SystemMmu + PageTableWalker, Phase 4)
  -> [5] Physical address decode                         (DmaFabric AddressDecoder over SocAddressMap)
  -> [6] Physical region/target boundary splitting       (DmaFabric segmenter)
  -> [7] Burst/beat splitting                            (DmaFabric BurstSplitter)
  -> [8] Per-target queue + WRR arbitration + timing     (DmaFabric queues/WRR)
  -> [9] Target memory service                           (MemoryService target: QemuRamBackend/
                                                         SparseMemory/SRAM/DRAM front-end)
```

Phase 3 installs fixed hook points for stages 2–4: stage 2 default `ALLOW`, stages 3–4 default `BYPASS`
(identity mapping, one 4 KiB segment at a time) until Phase 4 replaces them with the firewall and SystemMmu.
No phase may reorder these stages or add a second translation/arbitration between stage 9 and memory.

Legacy path (before migration; no SystemC fabric/SMMU):

```text
ISP/LDC -> DmaChannel -> MasterSecureMemory(2/3) -> RemoteMemory
  -> Remote-Port dev20 -> QEMU master_as(2/3) -> QEMU DMA fabric
  -> QEMU SMMUv3 platform master (StreamID=fabric id) -> QEMU DRAM
```

Migrated/new SystemC path after QWP-4 route validation:

```text
IP -> stages [1]..[9] -> QemuRamBackend (RemoteMemory dev20, pre-translated/direct route)
  -> QEMU address_space_memory (no QEMU fabric/SMMU arbitration/translation) -> QEMU DRAM
```

CPU direct memory (`qemu_direct`): `QEMU CPU TCG -> QEMU MemoryRegion (machine->ram) -> QEMU DRAM`
(no SystemC fabric/SMMU visibility; recorded as bypass).

### 4.3 Canonical DMA transaction pipeline and component ownership

| Stage | Name | Owning component / phase | Contract |
|---:|---|---|---|
| 1 | Master identity and request validation | `DmaFabric` ingress + `DmaMasterRegistry` (Phase 3; attributes from Phase 1) | Known `logical_master_id`/`stream_id`, legal command/length/alignment, 64-bit overflow-safe address range, payload handle valid; unknown master/malformed request → explicit error, no side effect. |
| 2 | Security/firewall validation | `Firewall` (Phase 4; Phase 3 hook default ALLOW) | Master/security/privilege/region policy check before any translation or memory access; denial returns explicit fault, no target side effect. |
| 3 | IOVA segmentation at 4 KiB boundaries | `SystemMmu` translation front-end (Phase 4; Phase 3 BYPASS hook segments at 4 KiB/register boundaries) | Split request into segments contained in one 4 KiB IOVA page before any descriptor lookup; each segment translated/permission-checked independently. |
| 4 | SMMU translation and per-segment permissions | `SystemMmu` + `PageTableWalker`/TLB (Phase 4) | Per-segment BLOCK/BYPASS/TRANSLATE/ABORT outcome, permission/security validation, TLB/generation checks, fault record; walker uses dedicated direct path below. |
| 5 | Physical address decode | `DmaFabric` `AddressDecoder` over `SocAddressMap` (Phase 3) | Mapped region/target check on each translated PA segment; unmapped/out-of-range → explicit address fault, no target side effect. |
| 6 | Physical region/target boundary splitting | `DmaFabric` segmenter (Phase 3) | Split before any `SocAddressMap` region or target boundary so no segment/burst crosses regions/targets/permissions; adjacent segments may route to different targets. |
| 7 | Burst/beat splitting | `DmaFabric` `BurstSplitter` (Phase 3) | Split by max burst (default 256 B), beat (16 B), max 16 beats; never cross a 4 KiB or region/target boundary already split in stages 3/6. |
| 8 | Per-target queue and arbitration | `DmaFabric` queues + WRR/age policy + timing accounting (Phase 3) | Bounded per-master/target queues; backpressure/`QUEUE_FULL`; deterministic WRR; `DEVICE_STRICT` ordering; no duplicate per-IP DMA timing once migrated. |
| 9 | Target memory service | `MemoryService` target (`QemuRamBackend`, `SparseMemory`/SRAM, DRAM controller front-end) (Phase 2/5) | Range/permission enforcement; partial multi-chunk progress accounting; target errors explicit; no implicit fallback to QEMU RAM. |

**Page-table walker dedicated direct access path (Phase 4):**

- The walker has its own dedicated `MemoryService` direct path that **bypasses stages 2–4** (no firewall/SMMU
  recursion) and does not re-enter the translating fabric path; it may use a direct `QemuRamBackend`/
  `RemoteMemory` master0 route or an explicit SystemC `MemoryTarget` page-table backing.
- Permitted address range is explicit per configuration: a validated page-table pool/window
  `[pt_base, pt_base + pt_size)` (or per-context `[ttbr, ttbr + walk_table_bytes)` validated against width,
  alignment and non-overlap); descriptor fetches outside that range fault immediately
  (`WALKER_RANGE_FAULT`) and are never issued to memory.
- Access policy: read-only 8-byte aligned descriptor fetches, privileged, no execute, no peripheral/MMIO
  targets, no translation; write/atomic access from walker is rejected. The walker's permitted range and
  access policy are validated at context programming/reset and recorded in the SMMU fault/status capability.
- Walk/page-table timing is accounted explicitly as `T_page_walk_ns` in the fabric translation/service timing
  (or zero on TLB hit); it is not hidden in target latency or counted a second time.
- The concrete SystemMmu descriptor/register/walker ABI is normative in
  `12-hybrid-soc-phase4-smmu-firewall.md` (`## MMU-L1 ABI`): 64-bit little-endian descriptors, 40-bit IOVA
  3-level walk, concrete permission/reserved bits and custom context/MMIO registers. It is a reduced
  non-ARM-SMMUv3 model; no ARM SMMUv3 compliance is claimed.

## 5. Simulation time synchronization feasibility (Phase 0 extension)

Evidence found: QEMU Remote-Port stamps packets with `qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) - clk_base` and
supports `RP_CMD_SYNC` (`hw/misc/autovsoc-rport.c`); the bundled `remoteport_tlm` defaults to its
`remoteport_tlm_sync_loosely_timed` synchronizer when constructor `sync` is null (`remote-port-tlm.cc:271-290`).
Current plans/claims must not assume QEMU virtual time and SystemC `sc_time` are identical.

Phase 0 must add a time-sync prototype/report:
1. Measure QEMU virtual clock (`QEMU_CLOCK_VIRTUAL`) vs SystemC `sc_time` across blocking MMIO, DMA, IRQ and
   timed jobs; log both timestamps per transaction.
2. Determine whether blocking Remote-Port transactions can deadlock/drift, and how sync commands/packet
   timestamps map; test repeated sync intervals, idle gaps and sustained load.
3. Test timer/watchdog/interrupt timeout ordering across the boundary; check monotonic global timestamp.
4. Define an explicit sync policy/profile (e.g. loosely-timed sync at transaction boundaries vs untimed) and
   document that SystemC timed latency is accurate only within its own domain unless the prototype proves
   alignment. Do not claim synchronized SoC-global time before evidence exists.
5. Deliverable: `docs/architecture/qemu-systemc-time-sync.md` with measurements, limits and recommended sync
   mode; Phase 7 global timestamp/PTP/watchdog use this policy.

## 6. Address-map consistency manifest

**Chosen method (single method): one shared JSON manifest → generated QEMU header + generated SystemC header.**
No build consumes a separate hand-maintained table.

- **Canonical manifest:** `configs/soc_address_map.json` (schema version 1), fields:
  `manifest_version`, `schema_version`, `qemu_compat {baseline_commit, min_commit}` and per-region
  `{region, base, size, kind, owner, cpu_access, dma_access, backend, security_policy, reset_policy,
  mapping_owner, qemu_constant}`. Values are hex/strings normalized by the generator; duplicate/overlap/
  alignment/40-bit checks fail generation and startup.
- **Generator:** `tools/socmap_gen.py` (stdlib-only, deterministic, no network) validates the manifest and
  emits:
  1. `include/infrastructure/soc_address_map_generated.h` (SystemC side, checked in, consumed by Phase 1
     `SocAddressMap`/`DeviceMap` validation);
  2. QEMU header `include/hw/arm/autovsoc/autovsoc-v1-map.h` (generated/committed in the QEMU fork by QWP-1,
     consumed by QEMU machine registration/constants).
  The same generator version and `manifest_version`/hash are recorded in the generated headers.
- **Generated artifact/version rules:** both headers carry `SOC_ADDRESS_MAP_MANIFEST_VERSION`,
  `SOC_ADDRESS_MAP_GENERATOR_VERSION` and a manifest content hash; generated files are never edited by hand.
  Changing the manifest requires regenerating both headers in the same change; QEMU fork PR must state
  `qemu_compat.baseline_commit`/`min_commit` and update the QEMU generated header.
- **CI drift test:** `tests/platform/test_manifest_drift.cpp` plus a `make check-manifests` CI target:
  regenerate both headers to a temp output and diff against checked-in artifacts; regenerate from the
  manifest and compare numeric constants against QEMU `include/hw/arm/autovsoc/autovsoc-v1.h`
  (`qemu_compat.baseline_commit` pinned in the manifest) and legacy `DeviceMap`; verify manifest version/hash
  and reject unknown/newer schema versions. Any drift fails the build/test with a deterministic diff.
- **DRAM reconciliation:** QEMU `AUTOVSOC_V1_DEFAULT_DRAM_SIZE` is 1 GiB; the manifest records the actual
  machine RAM size (default 1 GiB, or explicitly `-m 512M` in QEMU launch and recorded in the manifest).
  Cosim startup/run manifest validates QEMU launch size equals manifest; never silently assume 512 MiB while
  QEMU has 1 GiB.

## 7. Revised phase dependency graph

This graph matches each phase plan's `Depends on` section. Phases 6–10 are not a single chain: Phase 8
depends on Phase 7; Phases 9 and 10 both consume Phase 7/3/4 infrastructure and may run in parallel; Phase 10
does not depend on Phase 9.

```text
Phase 0 -> Phase 1 -> Phase 2 -> Phase 3 -> Phase 4 -> Phase 5 -> Phase 5.5 (MUST-PASS)
  [no QEMU source edits] [SystemC only]                                  |
                                                                         |
             +---------------------------+---------------------------+   |
             |                           |                           |   |
             v                           v                           v   |
       Phase 6 Camera/CSI        Phase 7 System control/         Phase 10 HSIO/peripherals
       (consumes Phase 3          MHU/IRQ/clock/reset/          (CAN/Eth first, then PCIe/UFS;
        ISP/LDC/SIP migration)    power/timestamp                 depends Phase 3/4/7 + 5.5;
             |                    (single infra owner)            may overlap Phase 9 once
             |                           |                       Phase 3/4/7 interfaces stable;
             |                 +---------+---------+             NO Phase 9 dependency)
             |                 |                   |                   |
             |                 v                   v                   |
             |           Phase 8 NPU/Display  Phase 9 SAIL/SCP        |
             |           (requires Phase 7)   (uses Phase 7 infra;    |
             |                                depends Phase 3 + 5.5) |
             |                 |                   |                   |
             +-----------------+---------+---------+-------------------+
                                       v
                         Phase 11 Full verification/release
```

- **Phase 6** depends on Phase 5.5 plus Phase 3's completed ISP/LDC/SIP migration (and Phase 2/4/5 paths);
  it does not re-migrate them.
- **Phase 7** depends on Phase 5.5 and Phase 1/2/3/4; it is the single owner of clock/reset/power/MHU/IRQ/
  timestamp/system DMAC used by Phases 8, 9 and 10.
- **Phase 8** explicitly depends on Phase 7 (and Phase 3/5/5.5).
- **Phase 9** depends on Phase 7 infrastructure, Phase 3 fabric, Phase 1 registries/config, Phase 5.5 gate and
  Phase 0 CPU matrix; its CAN/Ethernet abstract peer has no Phase 10 dependency.
- **Phase 10** depends on Phase 3/4/7 and Phase 5.5; it may overlap Phase 9 once Phase 3/4/7 interfaces are
  stable and does not depend on Phase 9.
- **Phase 5.5** is inserted immediately after Phase 5 and before any additional complex IP; it is a mandatory
  integration gate using real QEMU guest firmware execution (see `21-hybrid-soc-phase5.5-bootable-slice.md`).
- **QWP-1..4** (§1.7) are a parallel QEMU-repository work package, not a cosim phase; each QWP gates the
  guest-visible feature that needs it (QWP-4 is required before Phase 3's migrated DMA path is used in
  Phase 5.5).

## 8. Plan-level traceability and acceptance map

| Review item | Authoritative plan section | Acceptance / traceability |
|---|---|---|
| Phase 0 / QEMU source-change boundary | §1.7 QWP; `08` review corrections; `09` Phase 1 scope | Phase 0/1 acceptance: zero QEMU source edits; QWP table defines repo/deps/code/qtests/gates; 08/09 tests assert manifest/contracts + explicit `UNSUPPORTED`. |
| Canonical DMA pipeline | §4.2–4.3; `11` review corrections/behavior; `12` ownership/scope | Phase 3/4 tests run the same 9-stage order (master→firewall→IOVA split→translate→PA decode→PA region split→burst split→queue/WRR→target); doc 20/11/12 use identical order; walker direct path range/policy tests in `test_smmu`. |
| Phase 5.5 guest-side execution | `21` scope/harness/acceptance; §1.7 QWP gates | Guest firmware under QEMU TCG performs MMIO/DMA/poll/IRQ/verify; host only boots/collects; non-identity SMMU translation + fault/no-side-effect tests; 19 repeats slice. |
| Owned DMA payload | §4.3; `11` Interfaces/Tasks/Tests | `DmaRequest`/`DmaBurst` use refcounted `DmaPayloadHandle`; enqueue/release/cancel/reset lifetime tests; no raw `uint8_t*` in queued objects. |
| Timing units | `11` Fabric behavior/Tests | Formula `T_fabric_transfer_ns = setup_latency_ns + ceil(burst_bytes * 1e9 / bytes_per_second)`; all timing terms explicitly `_ns` (or `sc_time` conversion documented); timing tests assert units/no double count. |
| Address-map manifest method | §1.3, §6; `09` files/tests | One canonical JSON + `tools/socmap_gen.py` → generated SystemC + QEMU headers; manifest/schema version, QEMU compat baseline, content hash, CI diff/regeneration drift test. |
| Dependency graph consistency | §7; phase plan `Depends on` headers | Graph shows Phase 8 depends Phase 7; Phase 9 uses Phase 7; Phase 10 depends 3/4/7, overlaps Phase 9, no Phase 9 dependency; Phase 6 consumes Phase 3 migration. |
| MMU-L1 ABI | `12` MMU-L1 ABI section; §4.3 walker policy | Concrete bit-field table, 40-bit IOVA 3-level indexing, permissions/security/reserved-bit behavior, context registers/invalidations, walker range/access policy; tests cover descriptor/endian/reserved/width/fault; no ARM SMMUv3 compliance claim. |
