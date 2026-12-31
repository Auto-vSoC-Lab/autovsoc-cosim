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
  separate QEMU MemoryRegions.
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

- Single versioned manifest (`configs/soc_address_map.json` or equivalent generated C++) defines base/size/
  owner/kind for every region. QEMU machine registration and SystemC `SocAddressMap` both consume it; no
  duplicated literal tables. CI consistency test compares manifest against QEMU `autovsoc-v1.h` constants and
  legacy `DeviceMap`.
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
- If QEMU wire expansion is not approved in the phase, new IPs remain MMIO-pollable/test-only; do not claim
  guest IRQ delivery. The new wires device/QEMU mapping is a separate coordinated QEMU-fork change + qtests.
- IRQ source IDs/vectors validated unique; no duplicate GIC owner per CPU domain (QEMU GIC remains owner until
  a validated SystemC GIC profile exists).

### 1.5 SystemC → QEMU CPU reset/release and power control

- Current device 90 direction is QEMU→SystemC reset notification only; SystemC has no channel to reset/release
  a QEMU CPU. Define a separate control contract (manifest-allocated control device, e.g. 201; request/reply
  with domain_id, action `RESET_ASSERT/RELEASE`, `HALT`, `STOP`, `DEBUG_SNAPSHOT`, `POWER_STATE_REQUEST`,
  result status).
- QEMU backend implements validation (known domain, legal state transition) and executes CPU reset/release
  through QEMU reset/CPU APIs; unsupported actions return explicit error. Phase 1 defines the interface and
  returns `UNSUPPORTED` until the QEMU control endpoint is implemented; no fake CPU control.
- This QEMU control endpoint patch is Phase 0/1 architecture freeze work (coordinated QEMU change + qtests),
  not an implicit assumption of existing bridge.

### 1.6 QEMU qtest strategy for new SystemC device groups

- For each manifest `qtest_group`, add a qtest that: boots QEMU machine, reads ID/version through proxy,
  performs MMIO read/write, checks IRQ routing/status/W1C, exercises reset and one negative/error path.
- Tests run with fresh `AUTOVSOC_SC_BIN` and exact QEMU build; no phase gate without its group qtest.
- Legacy group qtests stay unchanged; manifest consistency test is a CI gate.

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
|   -> DmaFabric (burst/queue/WRR/timing) -> SystemMmu + Firewall     |
|   -> Memory targets (DRAM timing front-end, SRAMs)                  |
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
| Migrated ISP/LDC through SystemC fabric | SystemC `DmaFabric` | SystemC `SystemMmu` (or explicit BYPASS) | **Pre-translated route required**: option A `master_id=0` direct to `address_space_memory` (must verify QEMU/qtests); option B new manifest master route; never 2/3 (would double fabric/SMMU) | Decision D3 to validate in Phase 0/3 with QEMU source; migration gated |
| New NPU/GPU/DPU/Codec/camera masters | SystemC `DmaFabric` | SystemC `SystemMmu`/BYPASS | Pre-translated/direct route (same contract as migrated) | New logical master IDs/StreamIDs; no QEMU translation |
| CPU direct load/store/fetch | QEMU TCG memory path | QEMU CPU MMU | N/A | Bypasses SystemC fabric; `qemu_direct` documented |
| QEMU-native un-migrated masters (CSI/DPU/etc. while QEMU-owned) | QEMU | QEMU | QEMU internal | No SystemC ownership until owner transfer |
| SMMU page-table walker | N/A | SystemC SMMU walker | Dedicated direct memory path (bypass SMMU/firewall recursion): QemuRamBackend master0 or MemoryService target | Walker never re-enters SMMU/firewall |

Rule: one authoritative fabric and one authoritative SMMU per transaction path; no double arbitration/timing/
translation. QEMU master IDs 0/2/3 remain legacy routing keys; new `logical_master_id`/`stream_id` are separate
namespaces. A new/verified pre-translated QEMU route (or validated master 0) is required before any SystemC-
fabric/SMMU path can commit to QEMU RAM; this is an explicit Phase 0/1 architecture gate, not assumed.

### 4.2 Diagrams

```text
Legacy (before migration):
 ISP/LDC -> DmaChannel -> MasterSecureMemory(2/3) -> RemoteMemory
   -> Remote-Port dev20 -> QEMU master_as(2/3) -> QEMU DMA fabric
   -> QEMU SMMUv3 platform master (StreamID=fabric id) -> QEMU DRAM

Migrated/new SystemC path (Phase 3/4; requires validated pre-translated route):
 IP -> DmaInitiator -> SystemC DmaFabric (burst/queue/WRR/timing)
   -> SystemC Firewall/SMMU (BYPASS or TRANSLATE IOVA->PA)
   -> QemuRamBackend (RemoteMemory dev20, pre-translated/direct route)
   -> QEMU address_space_memory (no QEMU fabric/SMMU translation) -> QEMU DRAM

CPU direct memory (qemu_direct):
 QEMU CPU TCG -> QEMU MemoryRegion (machine->ram) -> QEMU DRAM
 (no SystemC fabric/SMMU visibility; recorded as bypass)
```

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

- Add versioned manifest `configs/soc_address_map.json` (or generated C++ header + checked-in JSON) with
  `{region, base, size, kind, owner, cpu_access, dma_access, security, reset_policy, mapping_owner,
  qemu_constant}`.
- CI/test consistency check compares manifest to QEMU `include/hw/arm/autovsoc/autovsoc-v1.h` constants and
  legacy `DeviceMap`; drift fails build/test. QEMU machine registration and SystemC `SocAddressMap` derive
  from the same manifest (or generated file); no duplicate literal maps.
- Reconcile DRAM capacity: QEMU `AUTOVSOC_V1_DEFAULT_DRAM_SIZE` is 1 GiB; config must record the actual
  machine RAM size (default 1 GiB or explicitly pass `-m 512M` in QEMU launch and record it), never silently
  assume 512 MiB while QEMU has 1 GiB.

## 7. Revised phase dependency graph

```text
Phase 0 (feasibility + QEMU rebuild + time sync + bridge/address-map/memory contracts)
   |
   v
Phase 1 (config/registries/SocAddressMap/ProcessorDomain/generic proxy manifest)
   |
   v
Phase 2 (MemoryService + memory accessibility matrix)
   |
   v
Phase 3 (DmaFabric + ISP/LDC/SIP migration) --+
   |                                          |
   v                                          |
Phase 4 (SystemMmu + firewall)                |
   |                                          |
   v                                          v
Phase 5 (DRAM controller) ---> Phase 5.5 Bootable Hybrid Vertical Slice (must-pass)
                                      |
        +-----------------------------+-----------------------------+
        v                             v                             v
Phase 6 Camera pipeline        Phase 7 System control/MHU/IRQ   Phase 8 NPU/Display
                                      |
                                      v
                              Phase 9 SAIL/SCP (uses Phase7 MHU/clock/reset; abstract CAN/Eth peer)
                                      |
                                      v
                              Phase 10 HSIO/peripherals (real CAN/Eth first, then PCIe/UFS; may overlap Phase9 after interfaces stable)
                                      |
                                      v
                              Phase 11 Full verification/release
```

Phase 5.5 is inserted immediately after Phase 5 and before any additional complex IP; it is a mandatory
integration gate using real QEMU software execution (see `21-hybrid-soc-phase5.5-bootable-slice.md`).
