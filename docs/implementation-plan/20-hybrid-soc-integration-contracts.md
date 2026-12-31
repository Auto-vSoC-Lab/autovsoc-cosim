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

- Define a versioned `QemuProxyManifest` (generated/checked in; see §6):
  entry = `{group_id, name, rp_device_id, region_id, owner, irq_aggregator_id, reset_domain, qtest_group}`.
  **`region_id` references `configs/soc_address_map.json`**, which is the sole authority for numeric
  `mmio_base`/`mmio_size` and ownership/access fields; `ip_manifest.json` must not carry duplicate base/size
  fields (schema/generator rejects them).
- QEMU machine instantiates the generic `autovsoc-rport-proxy` for each manifest entry (same device type,
  configurable `dev-id`, `addr-base`, `size` resolved from the region ID; no per-IP QEMU class). Large IP groups
  may use one grouped window (e.g. system-control group / media group) with SystemC-side subregion decode; do
  not require 20–30 separate QEMU MemoryRegions. This QEMU-side registration is implemented by **QWP-1**
  (§1.7); Phase 1 only defines, validates and dumps the manifest contract.
- SystemC side binds one `RegTlmBridge`/address-decoder per manifest entry to the group/register target;
  `SocAddressMap` and `DeviceRegistry` validate one owner per aperture.
- Legacy entries 1–6/20/90/500 remain exactly as today; new entries must not alias legacy windows.

### 1.1.1 Access-width contract for new SystemC IP groups (P0-1)

Current legacy `RegTlmBridge` accepts only 4-byte transfers (`data_length == 4`) and the legacy dev 1–6 ABI
remains unchanged. For **new manifest groups** the contract is explicit **32-bit LOW/HIGH register pairs**;
there is no implicit bridge-wide 64-bit extension and no change to legacy 32-bit semantics:

- Supported transport widths: **32-bit aligned** on Remote-Port/SystemC register targets (4-byte
  `data_length == 4`), matching the legacy bridge; **guest-visible 64-bit aligned** accesses are supported by
  QWP-1 generic proxy translation into two 32-bit accesses. 8/16-bit or unaligned accesses to new groups are
  unsupported and return an explicit bus/register error (legacy groups keep their existing behavior).
- Every 64-bit logical register occupies an **8-byte-aligned slot**: `LOW` at offset `O` (bits `[31:0]`) and
  `HIGH` at `O+4` (bits `[63:32]`). Values are **little-endian**: 64-bit value = `(HIGH << 32) | LOW`.
- **Guest 64-bit access:** QWP-1 proxy accepts an aligned 64-bit guest read/write and splits it into two
  aligned 32-bit Remote-Port transactions in ascending address order (**LOW then HIGH**) for writes and reads.
  The SystemC register bank implements the low-then-high commit rule below, so a guest 64-bit store is
  atomic at the register-bank commit point; a guest 64-bit load obtains a coherent snapshot.
- **Partial 32-bit writes:** an aligned 32-bit write updates only the addressed half (no implicit write to the
  other half) immediately for ordinary configuration/status registers; writes to reserved/high-zero fields
  must preserve reserved bits (write-ignored/zero on read or explicit error per register map). Registers
  explicitly marked **commit-on-HIGH** (e.g. `SMMU_INV_CMD`): LOW write stages the low half (no side effect),
  HIGH write atomically commits `{staged LOW, HIGH}` and triggers the side effect once; a single 64-bit guest
  store naturally performs LOW then HIGH. Software using two 32-bit writes must use **LOW then HIGH** order.
- **Multi-CPU concurrency and incomplete pairs:** staging/snapshot state is **per `(requester_id, register)`**
  where `requester_id` is the 16-bit CPU/initiator identity defined in §1.1.2; legacy paths default to
  requester 0. State is never shared across different requesters, so CPU A's LOW write cannot combine with
  CPU B's HIGH write.
  - QWP-1 serializes a single guest 64-bit access's two 32-bit transactions (same requester, no interleaving
    by that requester) and forwards the same `requester_id` on both; SystemC locks each register access
    atomically. Different CPUs' accesses may interleave, but each commits only its own staged pair; last
    commit wins on the same register.
  - An incomplete pair is handled deterministically per requester: a pending LOW stage remains valid only
    until that requester's next register access; an access to a different register or a new LOW write to the
    same register discards the old pending LOW with **no side effect**. A HIGH write to a commit-on-HIGH
    register without a matching pending LOW from the same requester is an explicit incomplete-pair error
    (e.g. `SMMU_INV_STATUS.ERROR_CODE=INCOMPLETE_PAIR`) with no side effect; it does not consume another
    requester's pending pair. A lone HIGH never silently commits a stale LOW shadow.
  - Tests cover two requester IDs interleaving LOW/HIGH, incomplete LOW without HIGH, HIGH without LOW,
    pending pair discarded on another register access, and per-requester snapshot isolation.
- **Partial 32-bit reads:** an aligned 32-bit read of LOW returns the current low half and latches the current
  HIGH half into a per-`(requester_id, register)` snapshot; the following HIGH read returns the latched
  snapshot. A 64-bit guest load (split LOW then HIGH) therefore returns a coherent snapshot; another
  requester's reads cannot overwrite or tear this snapshot. A lone HIGH read without a preceding LOW read
  returns the current HIGH half (not a coherent pair) as documented per register.
- **QEMU proxy compatibility:** QWP-1 `autovsoc-rport-proxy` must expose/accept aligned 32-bit and 64-bit
  accesses with the above split/ordering/error/requester_id behavior; it must reject 8/16-bit or unaligned
  guest accesses explicitly and must not change the legacy dev 1–6 proxy behavior. Tests must cover 32-bit
  LOW/HIGH sequences, native 64-bit guest loads/stores, multi-requester interleaving and incomplete pairs
  (including commit-on-HIGH side effects and snapshot reads).

### 1.1.2 `requester_id` transport definition (P1-1, normative before QWP-1)

`requester_id` is a **16-bit unsigned CPU/initiator identity** used only for per-requester register staging/
snapshot state. It is distinct from Remote-Port `master_id` (DMA routing key `0/2/3`) and from SMMU `stream_id`;
`master_id` must never substitute for requester identity. It must distinguish individual vCPUs, e.g. APP CPU0
and APP CPU1 get different IDs (not merely an "APP domain" ID).

- **QEMU source of identity:** QWP-1 switches the generic proxy MemoryRegionOps to `.read_with_attrs`/
  `.write_with_attrs` and derives `requester_id` in this priority order:
  1. if `MemTxAttrs.requester_id != 0`, use its low 16 bits;
  2. else if the MMIO callback has a non-null initiating vCPU (`current_cpu` in the TCG callback),
     `requester_id = (uint16_t)(current_cpu->cpu_index + 1)` (1-based; `autovsoc-v1` six CPUs give global
     indices 0..5 → IDs 1..6, so APP CPU0/CPU1 are distinct 1/2; 0 remains reserved for unknown/legacy);
  3. else `requester_id = 0` (unknown/non-vCPU/legacy path; per-requester isolation is not claimed).
  QWP-1 must verify two APP vCPU accesses produce different requester IDs; if the vCPU identity is unavailable
  in a callback path, that path uses 0 and must not claim multi-CPU pair isolation.
- **Protocol capability negotiation:** define `CAP_BUSACCESS_EXT_REQUESTER_ID = 5` (next after existing
  `CAP_ATS = 4`) in the Remote-Port HELLO capability list; both peers must advertise it and it requires
  `CAP_BUSACCESS_EXT_BASE`. The QEMU fork currently advertises no capabilities and negotiates legacy v4.x
  busaccess; with no capability negotiation, the requester extension is absent and SystemC uses
  `requester_id = 0` (legacy v4.x path remains functional and existing 37 qtests pass unchanged). Multi-CPU
  pair isolation is guaranteed only when this capability is negotiated.
- **Packet layout when negotiated:** busaccess uses the extended base layout plus a requester extension
  (`rp_pkt_busaccess_ext_requester_id`): `rp_pkt_busaccess_ext_base` followed by `uint32_t requester_id`
  (bits[15:0] = 16-bit requester ID; bits[31:16] reserved zero) and `uint32_t requester_reserved` (must be 0).
  Wire fields are big-endian like the rest of Remote-Port; `data_offset` points after this extension and
  `next_offset` is 0 unless another extension follows. The same struct/capability ID/parse/encode changes are
  made in both the cosim `third_party/libsystemctlm-soc/libremote-port` fork and the QEMU fork under QWP-1;
  no half-negotiated packet is allowed (if either side lacks the capability, use legacy busaccess layout).
- **Preserved across 64-bit split:** the two 32-bit Remote-Port transactions produced by one guest 64-bit MMIO
  access carry the **same requester_id**, in LOW→HIGH order, without interleaving from that same requester.
  Different vCPUs may interleave; SystemC locks each 32-bit register access and keys staging/snapshot by
  `(requester_id, register)`. QWP-1 qtest must verify: capability negotiated/absent fallback, two APP vCPUs
  produce distinct IDs, and a split 64-bit pair keeps one ID; `master_id` routing keys 0/2/3 are unaffected.

### 1.2 Remote-Port device ID allocation

- Reserved forever: 1–6 legacy proxies, 20 memory, 90 control, 500 legacy IRQ wires.
- New SystemC device/group IDs allocated from fixed manifest ranges: **100–199** new IP proxy groups,
  **200–299** control endpoint devices (e.g. QWP-3 device 201), **300–399** IRQ wire/aggregator devices
  (e.g. QWP-2 generic wires device 300), **400–499** reserved. Allocation is manifest-controlled, unique, and never
  reused for a different device; no dynamic IDs at runtime.
- Device ID is separate from QEMU `master_id` and StreamID; never reuse a device ID as a master ID.

### 1.3 MMIO aperture mapping

- **Sole numeric authority:** `configs/soc_address_map.json` is the only manifest containing numeric address/
  aperture fields (`base`, `size`, kind/owner/access/security/reset/mapping fields). `configs/ip_manifest.json`
  entries reference a **`region_id`**; they must not duplicate `mmio_base`/`mmio_size` (schema validation
  rejects duplicate/unknown numeric fields or unresolved region IDs).
- Chosen method: deterministic `tools/socmap_gen.py` resolves proxy entries through region IDs and produces
  **both** `include/infrastructure/soc_address_map_generated.h` (SystemC) and the QEMU fork header
  `include/hw/arm/autovsoc/autovsoc-v1-map.h` (committed by QWP-1) from the single `soc_address_map.json`
  (plus cross-checked `ip_manifest.json` region references); neither build parses a duplicate table. Exact
  schema/generator/version/CI rules are in §6. CI regenerates/diffs checked-in headers and compares against a
  pinned QEMU checkout's `autovsoc-v1.h` baseline constants and legacy `DeviceMap`; tooling uses relative repo
  paths and a CI/env-supplied QEMU checkout path, never a hard-coded developer path.
- Existing QEMU bases win until an explicit coordinated migration (spec §7 conflicts recorded in
  `07-hybrid-soc-overview.md` §4). New windows must be chosen from free ranges in the actual map; resolved
  conflicts are listed in the manifest change log.

### 1.4 Interrupt aggregation / wire expansion

- Legacy wires device 500 lines 0..7 remain unchanged (HSM done/err/alert, TRNG, SecDebug, BootCtrl, ISP, LDC).
- New IPs use an `IrqRouter`/`IrqAggregator` source registry (source_id, target domain, vector, level/edge,
  latch/W1C, reset, security routing) — not ad-hoc wires.
- Proposed QEMU contract: add a **new generic wires device instance** (manifest-allocated device ID, e.g.
  300-range; 32 lines default, manifest-configurable up to hard cap) whose lines QEMU machine maps to AP GIC
  SPIs / Safety GIC SPIs / SCP/Security NVIC inputs per manifest entry. SystemC `IrqRouter` drives aggregated
  per-IP sources onto those lines; each IP retains its own MMIO IRQ status/enable/W1C for cause identification.
- If QEMU wire expansion is not approved, new IPs remain MMIO-pollable/test-only; do not claim guest IRQ
  delivery. The new wires device/QEMU mapping is separate **QWP-2** in the QEMU fork (§1.7), with its own
  qtest gate; no Phase 0/1 QEMU source edit.
- IRQ source IDs/vectors validated unique; no duplicate GIC owner per CPU domain (QEMU GIC remains owner until
  a validated SystemC GIC profile exists).

### 1.5 SystemC → QEMU CPU execution-state / reset control and power-domain ownership

- Current device 90 direction is QEMU→SystemC reset notification only; SystemC has no channel to reset/release
  a QEMU CPU. Define a separate execution-state control contract (manifest-allocated control device, e.g. 201;
  request/reply with domain_id, action `RESET_ASSERT`, `RESET_RELEASE`, `HALT`, `STOP`, `DEBUG_SNAPSHOT`,
  correlation/result status). `POWER_STATE_REQUEST` is **not** a QEMU CPU control action.
- **Separate ownership:** SystemC `PowerDomainRegistry`/`PowerController` (Phase 7) is the sole owner of
  modeled power-domain state (`ON/RETENTION/OFF/TRANSITION/FAULT`), transition admission and power gating.
  QWP-3 controls only **QEMU CPU execution/reset state**; it must not mutate or claim SystemC power-domain
  state. Requests to change power-domain state go to the SystemC power controller, never to QEMU.
- `HALT`/`STOP`/`RESET_ASSERT`/`RESET_RELEASE` do not remove power, do not model retention loss, and must not
  be reported as hardware power removal/`POWERED_OFF`. QEMU CPU memory/architectural state remains governed by
  QEMU reset/execution semantics; if physical power removal/retention of a QEMU CPU is ever modeled, it
  requires a separate explicitly modeled and tested feature (not QWP-3).
- QEMU backend validates known domain/action/legal execution-state transition and executes reset/halt/stop via
  QEMU CPU/reset APIs; unsupported actions return explicit error and status tags distinguish execution state
  from power state. Phase 1 defines the SystemC-side interface and returns `UNSUPPORTED` until QWP-3 (§1.7)
  passes; no fake CPU control and no fabricated power-state result.
- The QEMU control endpoint is implemented in the QEMU fork repository under QWP-3, not as a Phase 0/1 cosim
  source change and not as an implicit assumption of the existing bridge.

### 1.6 QEMU qtest strategy for new SystemC device groups (aligned with §1.7 QWP split)

Qtest ownership is split by QWP; do not combine or require unpassed QWP functionality:

- **QWP-1 generic proxy / QWP-1-only qtest group:** for each manifest `qtest_group` on a new SystemC proxy
  group, add a QWP-1 qtest that boots the machine, reads ID/version through the generic proxy, performs
  32-bit LOW/HIGH and 64-bit guest MMIO read/write (with requester_id/legacy fallback), exercises reset and
  one negative/error path, and checks **IP-local IRQ status/enable/W1C registers via MMIO** (register
  read/write semantics only, not new wire delivery). Do not include IRQ-wire mapping/delivery or CPU
  execution/reset-control tests here.
- **QWP-2 IRQ wires:** IRQ **delivery** through new wires beyond legacy dev 500 lines 0..7 belongs to QWP-2
  tests (route matrix, line status/W1C/reset, duplicate/out-of-range rejection). IP-local status/W1C via MMIO
  remains QWP-1; polling status without new wires is valid and does not require QWP-2.
- **QWP-3 CPU execution/reset control:** SystemC→QEMU CPU reset/release/halt/stop/debug snapshot tests belong
  to QWP-3. Resetting an IP through legacy dev 90 is a legacy path and does **not** require QWP-3; no
  `POWER_STATE_REQUEST`/power-removal test belongs here.
- Tests run with fresh `AUTOVSOC_SC_BIN` and exact QEMU build; no feature gate without its own QWP qtest.
  Legacy group qtests stay unchanged; manifest consistency test is a CI gate. A manifest `qtest_group` entry
  records which QWP test owns it (QWP-1 for proxy group; optional QWP-2/QWP-3 entries separate).

### 1.7 QEMU integration work package (QWP) — separate from Phase 0/1 cosim work

**Boundary:** Phase 0 and Phase 1 in the cosim repository (`autovsoc-cosim`) make **no edits to QEMU source**.
Phase 0 is feasibility/evidence/rebuild; Phase 1 is the SystemC-side manifest, registries, contracts and tests
(returning explicit `UNSUPPORTED` for absent endpoints). Actual QEMU machine/device changes are a separate
**QEMU Integration Work Package (QWP)** executed in the QEMU fork repository, with its own commits, build and
qtests. This resolves the previous Phase 0/QEMU source-change contradiction.

**Repository/build/dependency facts:**
- QEMU repository (audit baseline observed in the current environment): `/home/duoq/autovsoc-src`, branch
  `feature/autovsoc-v1`, baseline HEAD `2187f4bf45a9c68fbcbe7d5dbbf827d96d5758b4`; build directory
  `/home/duoq/autovsoc-build`; existing qtests `tests/qtest/autovsoc-v1-test.c` (new QWP qtests added there
  or a sibling qtest file, run through the QEMU qtest harness with fresh `AUTOVSOC_SC_BIN`). **Tooling/scripts
  must not hard-code these developer paths**: use configurable `QEMU_SRC`/`QEMU_BUILD`/`QEMU_CHECKOUT`
  environment variables or CLI arguments with explicit errors if unset; repo-relative paths for cosim files.
- QWP depends on the frozen contracts/schemas produced by Phase 0/1 (manifest schema, address-map generator,
  IRQ/control wire contracts). QWP development may start in parallel with Phase 1 once Phase 0 acceptance
  freezes the schema/contracts, but must align to the Phase 1 generated manifest header and pass its qtest
  before its feature gate is enabled.
- Each QWP change is a normal QEMU-fork commit (or small series) with its own qtests, recorded by exact commit
  hash in the cosim release manifest. No QWP change may alter legacy ABI/device IDs 1–6/20/90/500, legacy
  windows, or existing 37 qtests. QWP-1, QWP-2, QWP-3 and QWP-4 qtests are separate and independently gated;
  do not require functionality from a QWP that has not passed.

| QWP | Expected QEMU-side code changes | Required qtest evidence (separate per QWP) | Gate: when it must pass |
|---|---|---|---|
| **QWP-1 Generic manifest-driven MMIO proxy groups + requester transport** | Make `autovsoc-rport-proxy` configurable (`dev-id`, `addr-base`, `size`), use `.read_with_attrs`/`.write_with_attrs` + `MemTxAttrs.requester_id` / `current_cpu->cpu_index+1` derivation (§1.1.2), register QEMU machine regions/groups from generated manifest header (`hw/arm/autovsoc-v1.c`, `hw/arm/autovsoc/*.c`, `hw/misc/autovsoc-rport-proxy.c`, headers). Add `CAP_BUSACCESS_EXT_REQUESTER_ID=5` to HELLO caps + `rp_pkt_busaccess_ext_requester_id` codec in QEMU fork and cosim `third_party/libsystemctlm-soc/libremote-port`; no per-IP QEMU class; implement §1.1.1 32/64-bit LOW/HIGH split, requester_id propagation, legacy v4.x fallback; legacy dev 1–6 unchanged. | Generic group only: boot + ID/version, 32/64-bit guest MMIO split/commit/snapshot, two APP vCPU accesses yield distinct requester_id, split pair keeps same ID, capability-present/absent fallback (absent maps requester 0), two-requester interleaving/incomplete-pair test, unaligned/8-bit rejection, reset, invalid/error path, IP-local IRQ status/W1C MMIO registers, region collision rejection, legacy qtests unchanged. Do not include IRQ-wire delivery or CPU-control tests. | Before **any new SystemC device group** (manifest group ID) is claimed guest-visible — including **mandatory for the SMMU guest MMIO window in Phase 5.5**. Legacy dev 1–6 remain usable without QWP-1. |
| **QWP-2 Generic IRQ wires / aggregator expansion** | Add manifest-allocated generic wires device (e.g. ID 300-range, 32 lines default, hard cap) and machine mapping of its lines to AP GIC SPIs / Safety GIC SPIs / SCP+Security NVIC inputs. | IRQ-only tests: route matrix per domain, line status/W1C/reset, out-of-range/duplicate line rejection, legacy dev 500 8-wire qtests unchanged. Do not include proxy/control tests here. | **Mandatory only when guest-deliverable new IRQ wires beyond legacy dev 500 lines 0..7 are used** (e.g. new IP IRQ route); otherwise the IP/fault status may be polled and QWP-2 is not required. |
| **QWP-3 SystemC→QEMU CPU execution-state / reset control endpoint** | Add control device/reply handler for domain-scoped execution/reset actions `RESET_ASSERT`, `RESET_RELEASE`, `HALT`, `STOP`, `DEBUG_SNAPSHOT`; validate domain/action/legal transition; invoke QEMU CPU/reset APIs; explicit error for unsupported actions. **No `POWER_STATE_REQUEST`, no power-domain authority, no power API calls**; SystemC power domains are owned by Phase 7 `PowerDomainRegistry`/`PowerController` and HALT/RESET must not report hardware power removal. | Control-only tests: RESET assert/release + CPU reset vector/restart, HALT/STOP behavior, illegal domain/transition errors, unsupported action error, legacy dev 90 unchanged; verify status/results distinguish execution state and never report power removal/retention. Do not include proxy/IRQ tests here. | **Mandatory only for SystemC-controlled QEMU CPU reset/release/halt/stop operations**; legacy dev 90 reset remains supported and QWP-3 is not required if the slice uses only legacy reset and no CPU control. Phase 1/SystemC returns `UNSUPPORTED` until QWP-3 passes. |
| **QWP-4 Pre-translated/direct DMA route (decision D3)** | Validate/implement the approved route for SystemC fabric/SMMU masters to QEMU RAM: either prove `master_id=0` direct to `address_space_memory` or add a manifest master route; ensure no QEMU DMA-fabric arbitration or QEMU SMMU translation occurs for this route. | DMA-route tests: SystemC DMA through QemuRamBackend/RemoteMemory dev20 reaches QEMU guest RAM with expected bytes; QEMU DMA fabric/SMMU counters/StreamID show no double translation/arbitration; error-path test. Keep separate from proxy/IRQ/control qtests. | **Mandatory for Phase 5.5 and Phase 3 migration** before migrated ISP/LDC/SIP or any SystemC fabric/SMMU master commits to QEMU RAM. Option A requires QEMU source proof (source inspection may suffice if no code change is needed) and a qtest; option B requires a QEMU code change + qtest. |

**Activation rule:** a guest-visible feature is enabled only when its corresponding QWP qtest passes with the
exact QEMU commit recorded in `AUTOVSOC_SC_BIN`/run manifest. If a QWP is not merged/tested, the feature stays
hardware-local/test-only or returns explicit `UNSUPPORTED`; never silently enable it based on manifest
presence, and do not require functionality from an unpassed QWP. QWP-5 (CPU-visible SystemC memory proxy for
new SystemC SRAMs) is explicitly deferred and is not required for Phase 0/1/5.5; it follows the same
repository/qtest/gate rules if later approved.

**Phase 5.5 QWP requirement matrix (not all QWPs are mandatory):**

| Phase 5.5 feature used | Required QWP |
|---|---|
| Guest programs SystemC SMMU via its MMIO window | **QWP-1 mandatory** (generic proxy group) |
| Pre-translated/direct SystemC DMA to QEMU guest RAM | **QWP-4 mandatory** |
| Guest-deliverable new IRQ wires beyond legacy dev 500 lines 0..7 | QWP-2 mandatory; if using legacy dev 500 completion IRQ or polling SMMU/IP status, QWP-2 is **not** required |
| SystemC-controlled QEMU CPU reset/release/halt/stop/power-state operations | QWP-3 mandatory only for execution-state control actions; legacy dev 90 reset is supported without QWP-3; power-domain state is SystemC-owned and no QEMU power-removal claim is made |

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
| DRAM `0x8000_0000` (QEMU default 1 GiB) | QEMU RAM | Direct QEMU TCG | `QemuRamBackend`/RemoteMemory dev20; master route per §4; backend limit `<4 GiB` (32-bit RemoteMemory) | Non-coherent; security per stream/firewall; >4 GiB unsupported unless backend extension | Preserve bytes on reset; controller state resets | QEMU machine + manifest; config must equal actual RAM size (serialized via `-m` or manifest; no silent 512 MiB vs 1 GiB mismatch) |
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

**Address width vs backend capability (segment-level partial completion — Option B):** 64-bit internal
interfaces and 40-bit IOVA/PA are the SoC model's address width, not a backend guarantee. Current
`RemoteMemory::xfer()` accepts only addresses `< 2^32` and does not cross 4 GiB; `QemuRamBackend` validates
each **segment/backend transaction** (address+length no overflow, within `<4 GiB` and actual QEMU RAM region)
before issuing any chunks for that segment, returning explicit `ADDRESS_ERROR` with no truncation and **no
side effect/partial bytes for that rejected segment**. Protocol/global DMA behavior is **segment-level
partial completion**, not request-wide preflight: if a logical DMA request was already split into segments
by IOVA/PA region splitting and an earlier segment was valid/committed, prior committed segments remain (no
rollback); `DmaResult.bytes_completed`/`bursts_completed` report exactly the committed segments/bursts, and
the fabric stops dispatching further segments on the first fault. The commitment is *no side effect within
the rejected segment*, not *no partial completion across the whole logical DMA request*. Option A
(request-wide preflight before any target dispatch) is not required. QEMU RAM above 4 GiB or a segment
crossing 4 GiB requires a separately proven backend/transport extension; the default `0x8000_0000` + 1 GiB
configuration is safe only because it lies below 4 GiB. SystemC-only targets may use 64-bit addresses within
their bounded sizes.

### 3.1 CPU–DMA cache visibility contract

`qemu_direct` makes **no hardware cache-coherency claim**. `DSB SY` only orders visibility in the QEMU memory
model; it is not a cache clean/invalidate on real hardware, and QEMU TCG does not model all hardware cache
behavior. Two explicit modes are mandatory in configuration/manifest and test reports:

| Mode | Contract |
|---|---|
| `simulation` | CPU–DMA shared buffers use the memory semantics supported by the QEMU backend; tests verify guest CPU writes are visible to SystemC DMA reads and DMA writes are visible to guest CPU reads. No cache-maintenance instruction is required or claimed as hardware cache control. |
| `hardware_oriented` | Software must use non-cacheable mappings or explicit cache clean/invalidate operations before/after DMA for shared buffers; the report records which cache-maintenance operations are modeled (QEMU TCG/guest effects) or skipped/assumed by the software contract. Model must not claim these were simulated as hardware cache operations unless separately modeled/tested. |

Required visibility test sequence (Phase 5.5 and verification): (1) guest CPU writes source/descriptor buffer,
(2) guest CPU triggers DMA, (3) SystemC DMA reads source and checks payload/digest, (4) SystemC DMA writes
destination, (5) guest CPU reads and verifies output, (6) run manifest/report records mode and which
cache-maintenance operations were modeled vs skipped. A passing Phase 5.5 test demonstrates visibility under
the selected simulation/model semantics, **not** hardware cache coherency.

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
  -> [2] Pre-translation firewall validation             (Firewall pre-check, Phase 4):
                                                         master identity, StreamID, security, privilege,
                                                         access type, allowed IOVA ranges only (no PA)
  -> [3] IOVA segmentation at 4 KiB boundaries           (SystemMmu front-end, Phase 4)
  -> [4] SMMU translation + per-segment permissions      (SystemMmu + PageTableWalker, Phase 4)
  -> [5] Physical address decode                         (DmaFabric AddressDecoder over SocAddressMap)
  -> [6] Post-translation region/target policy + split   (Phase 4 Firewall PA policy + DmaFabric segmenter):
                                                         physical region/target permissions after PA decode,
                                                         then split at physical region/target boundaries
  -> [7] Burst/beat splitting                            (DmaFabric BurstSplitter)
  -> [8] Per-target queue + WRR arbitration + timing     (DmaFabric queues/WRR)
  -> [9] Target memory service                           (MemoryService target: QemuRamBackend/
                                                         SparseMemory/SRAM/DRAM front-end) + target-level
                                                         memory-specific access policy
```

Phase 3 installs fixed hook points: stage 2 default `ALLOW`, stages 3–4 default `BYPASS` (identity mapping, one
4 KiB segment at a time), stage-6 **`PostTranslationPolicy`** hook default `ALLOW` (split still runs), and
stage 9 target policy in the MemoryService target. Phase 4 replaces stages 2–4 and the stage-6
`PostTranslationPolicy` hook with real firewall/SMMU logic without reordering. No PA-based policy may run
before the PA exists (stages 1–4 use IOVA/master/context attributes only); no second translation/arbitration
may be inserted between stage 9 and memory.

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
| 1 | Master identity and request validation | `DmaFabric` ingress + `DmaMasterRegistry` (Phase 3; attributes from Phase 1) | Known 16-bit `stream_id` and `logical_master_id`, legal command/length/alignment, 64-bit overflow-safe address range, payload handle valid; unknown master/malformed request/unsupported width → explicit error, no side effect. |
| 2 | Pre-translation firewall validation | `Firewall` pre-check (Phase 4; Phase 3 hook default ALLOW) | **Pre-translation only (IOVA/attributes, no PA):** master identity, StreamID, security state, privilege level, access type (read/write; execute/atomic unsupported) and configured allowed IOVA range policy. Denial → explicit fault (`IOVA_RANGE_DENIED`/`PERMISSION_DENIED`), no target side effect. |
| 3 | IOVA segmentation at 4 KiB boundaries | `SystemMmu` translation front-end (Phase 4; Phase 3 BYPASS hook segments at 4 KiB page boundaries) | Split request into segments contained in one 4 KiB IOVA page before any descriptor lookup; each segment translated/permission-checked independently. |
| 4 | SMMU translation and per-segment permissions | `SystemMmu` + `PageTableWalker`/TLB (Phase 4) | Per-segment BLOCK/BYPASS/TRANSLATE/ABORT outcome, descriptor/context permission/security validation, TLB/generation checks, fault record; walker uses dedicated direct path below. |
| 5 | Physical address decode | `DmaFabric` `AddressDecoder` over `SocAddressMap` (Phase 3) | Mapped region/target decode on each translated PA segment; unmapped/out-of-range → explicit address fault, no target side effect; no pre-translation policy uses the decoded PA. |
| 6 | Post-translation region/target policy (`PostTranslationPolicy`) + boundary splitting | Phase 4 `Firewall` `PostTranslationPolicy` implementation (Phase 3 hook default ALLOW) + `DmaFabric` segmenter (Phase 3) | **Only after PA exists:** validate PA against physical region/target permission policy (read/write/security/domain/owner), then split before any `SocAddressMap` region or target boundary so no segment/burst crosses regions/targets/permissions; adjacent segments may route to different targets. Denial → explicit fault (`PA_REGION_DENIED`), no target side effect. |
| 7 | Burst/beat splitting | `DmaFabric` `BurstSplitter` (Phase 3) | Split by max burst (default 256 B), beat (16 B), max 16 beats; never cross a 4 KiB or region/target boundary already split in stages 3/6. |
| 8 | Per-target queue and arbitration | `DmaFabric` queues + WRR/age policy + timing accounting (Phase 3) | Bounded per-master/target queues; backpressure/`QUEUE_FULL`; deterministic WRR; `DEVICE_STRICT` ordering; no duplicate per-IP DMA timing once migrated. |
| 9 | Target memory service + target-level policy | `MemoryService` target (`QemuRamBackend`, `SparseMemory`/SRAM, DRAM controller front-end) (Phase 2/5) | Target-level memory-specific access policy (range/RO/read-only/write policy/backend/security attributes) enforced in the selected target; partial multi-chunk progress accounting; target errors explicit; no implicit fallback to QEMU RAM. |

**Firewall policy separation (mandatory):**
- **Pre-translation (stage 2):** master identity, StreamID, security, privilege, access type and allowed IOVA
  ranges; must not use or assume a PA (none exists yet).
- **Post-translation (stage 6):** physical region/target permissions checked on the PA after stage-5 decode.
- **Target-level (stage 9):** memory-specific access policy inside `MemoryService`/the selected target.
- **StreamID width:** canonical `stream_id` is **16-bit unsigned** across `DmaAttributes` (`uint16_t`),
  StreamTable index, `SMMU_INV_CMD.stream_id` bits[31:16], fault record/`SMMU_FAULT_STREAM` bits[15:0], and
  `DmaMasterRegistry`; StreamTable size max 64 KiB/64 B = 1024 records, so configured StreamIDs are
  `0..(STRTAB_BYTES/64 - 1)` and any other 16-bit value returns `UNMAPPED_STREAM` (never aliases/truncates).

**DMA quiesce/drain for mapping change/reclamation (mandatory):** `SMMU_INV_CMD` does not cancel or drain
in-flight transactions. For the affected master/stream, software must: (1) stop issuing new DMA requests;
(2) wait until fabric per-master outstanding count is zero and all target completions are observed
(`DmaFabric` exposes quiesce/outstanding/drain status); (3) write new page-table/context records and `DSB SY`;
(4) issue invalidation and poll `INV_STATUS`; (5) re-enable/restart. Never reuse/free a buffer/mapping until
the same drain completes; invalidation alone does not prevent in-flight accesses using the old PA. Tests
cover old-mapping in-flight completion, new mapping only after drain+invalidation, and sentinel unchanged
after reclaim/drain.

**SMMU fault snapshot policy:** first-fault is sticky; simultaneous faults from multiple masters cannot tear
the fault registers. Reading `SMMU_FAULT_STATUS` or `SMMU_FAULT_INFO` LOW starts a per-requester snapshot
epoch copying **`FAULT_INFO`, `FAULT_IOVA`, `FAULT_PA`, `FAULT_STREAM` and `FAULT_OVERFLOW` (late count/
overflow)**; later faults increment global overflow/late count without overwriting the first-fault record.
W1C clears **only** the global latch/overflow/IRQ and never clears active per-requester snapshots; a snapshot
stays readable until the requester writes `SMMU_FAULT_RELEASE.RELEASE=1`, starts a new snapshot epoch, or
reset; a new fault after W1C latches a new global record without overwriting snapshots other CPUs are still
reading. Exact fields/lifecycle (`SMMU_FAULT_SNAPSHOT` epoch, `SMMU_FAULT_RELEASE`) are normative in doc 12.

**Page-table walker dedicated direct access path (Phase 4):**

- The walker has its own dedicated `MemoryService` direct path that **bypasses stages 2–4** (no firewall/SMMU
  recursion) and does not re-enter the translating fabric path; it may use a direct `QemuRamBackend`/
  `RemoteMemory` master0 route or an explicit SystemC `MemoryTarget` page-table backing.
- Permitted address ranges are explicit per configuration (exact fields in doc 12): the stream context table
  `[STRTAB_BASE, STRTAB_BASE + STRTAB_BYTES)` and page-table window
  `[WALKER_BASE, WALKER_BASE + WALKER_SIZE)` validated against width/alignment/non-overlap; descriptor/context
  fetches must be 8-byte aligned and within those ranges, else fault immediately (`WALKER_RANGE`) and are
  never issued to memory.
- Access policy: read-only 8-byte aligned fetches, privileged, no execute, no peripheral/MMIO target, no QEMU
  SMMU translation; write/atomic access from walker is rejected. The walker's permitted ranges and policy are
  validated at context programming/reset and recorded in fault/status capability.
- The guest-visible MMIO register ABI is 32-bit LOW/HIGH pairs per §1.1.1; context records/descriptors are
  normal little-endian 64-bit memory written by guest CPU. Because CPU writes to guest RAM bypass SystemC in
  `qemu_direct`, software must follow the mandatory sequence in doc 12 (write context/descriptors → `DSB SY` →
  `SMMU_INV_CMD` → poll `INV_STATUS` → start DMA); SystemC never auto-observes guest RAM writes.
- Walk/page-table timing is accounted explicitly as `T_page_walk_ns` in the fabric translation/service timing
  (or zero on TLB hit); it is not hidden in target latency or counted a second time.
- The concrete SystemMmu descriptor/register/walker ABI is normative in
  `12-hybrid-soc-phase4-smmu-firewall.md` (`## MMU-L1 ABI`): 64-bit little-endian descriptors, 40-bit IOVA
  3-level walk, concrete permission/reserved bits and custom context/MMIO registers. It is a reduced
  non-ARM-SMMUv3 model; no ARM SMMUv3 compliance is claimed.

### 4.4 Timing ownership (single owner per latency component)

| Timing component | Owner | Rules |
|---|---|---|
| Fabric setup/link transfer (`T_fabric_transfer_ns`) | Phase 3 DMA Fabric | NoC/link setup + `ceil(burst_bytes * 1e9 / fabric_link_bytes_per_second)`; link bandwidth is not DRAM bandwidth. |
| Queue wait / WRR / arbitration (`T_queue_wait_ns`, `T_arbitration_ns`) | Phase 3 DMA Fabric | Bounded queues and deterministic WRR; not DRAM bank queue time. |
| DRAM ACT/PRE/RCD/RP | Phase 5 DRAM Controller | Inside `T_target_service_ns`, returned once to fabric. |
| DRAM bank scheduling / queue | Phase 5 DRAM Controller | Per-bank/channel bounded scheduling; target service time. |
| DRAM read/write data burst transfer | Phase 5 DRAM Controller | Uses DRAM interface bandwidth (128-bit/modeled 8 GiB/s default), distinct from fabric link transfer; counted once. |
| Remote-Port transport delay | Not separately modeled | Follows Phase 0 `qemu-systemc-time-sync.md` policy; no hidden extra term in fabric/DRAM. |

Each component has exactly one owner; fabric link transfer and DRAM data burst are distinct links and both
may be counted once each, but neither may include the other's bandwidth/latency term. `T_target_service_ns`
appears once in `T_request_ns`.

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

**Measurable time-sync acceptance criteria (must be recorded in the Phase 0 report):**

| Property | Required evidence |
|---|---|
| Causality | An event that happens before another is never observed after its dependent event; cross-MMIO/IRQ/DMA transaction ordering logged. |
| Monotonicity | Each domain's timestamps never go backwards; global timestamp monotonic. |
| Deadlock | No hang when QEMU waits on SystemC and SystemC waits on QEMU; stress blocking MMIO/DMA/IRQ and idle gaps. |
| IRQ ordering | IP status/result is visible before the CPU observes the IRQ; W1C/ack ordering verified. |
| Timed job progress | After MMIO START returns `BUSY`, SystemC `SC_THREAD` worker continues progressing while QEMU TCG keeps executing guest instructions/polling. |
| Repeatability | Same inputs/schedule produce identical functional results and deterministic ordering. |

**Mandatory async worker progress scenario:** explicitly test
`QEMU TCG MMIO START → SystemC b_transport() sets BUSY=1 and returns → QEMU resumes guest execution/polling →
SystemC SC_THREAD wakes after wait(sc_time)/DMA → completion → IRQ to QEMU CPU`.
Report must state whether the actual execution model allows SystemC worker progress while QEMU runs guest
code. If it does not (e.g. blocking scheduling/loosely-timed lock prevents progress), record the limitation and
treat asynchronous timed jobs as blocked/failing Phase 0 acceptance rather than assuming concurrency.

## 6. Address-map consistency manifest

**Chosen method (single method): one shared JSON manifest → generated QEMU header + generated SystemC header.**
No build consumes a separate hand-maintained table.

- **Sole numeric authority — `configs/soc_address_map.json`** (schema version 1): fields
  `manifest_version`, `schema_version`, `qemu_compat {baseline_commit, min_commit, qemu_constants_header}`
  and per-region `{id, region, base, size, kind, owner, cpu_access, dma_access, backend, security_policy,
  reset_policy, mapping_owner, qemu_constant}`. Values are hex/strings normalized by the generator;
  duplicate/overlap/alignment/40-bit checks fail generation and startup. `configs/ip_manifest.json` entries
  reference **`region_id`** only (`{group_id, name, rp_device_id, region_id, owner, irq_aggregator_id,
  reset_domain, qtest_group}`); any `mmio_base`/`mmio_size`/duplicate numeric aperture field in the IP manifest
  is rejected by schema validation and generator. Numeric address/aperture fields exist only in
  `soc_address_map.json`.
- **Generator:** `tools/socmap_gen.py` (stdlib-only, deterministic, no network) resolves `region_id` references
  against `soc_address_map.json` and emits:
  1. `include/infrastructure/soc_address_map_generated.h` (SystemC side, checked in, consumed by Phase 1
     `SocAddressMap`/`DeviceMap` validation);
  2. QEMU header `include/hw/arm/autovsoc/autovsoc-v1-map.h` (generated/committed in the QEMU fork by QWP-1,
     consumed by QEMU machine registration/constants).
  The same generator version and `manifest_version`/hash are recorded in the generated headers; unresolved
  region IDs or duplicate aperture declarations abort generation.
- **Generated artifact/version rules:** both headers carry `SOC_ADDRESS_MAP_MANIFEST_VERSION`,
  `SOC_ADDRESS_MAP_GENERATOR_VERSION` and a manifest content hash; generated files are never edited by hand.
  Changing the manifest requires regenerating both headers in the same change; QEMU fork PR must state
  `qemu_compat.baseline_commit`/`min_commit` and update the QEMU generated header.
- **CI drift test / pinned QEMU checkout:** `tests/platform/test_manifest_drift.cpp` plus a
  `make check-manifests` CI target run `tools/socmap_gen.py --check` with:
  1. **pinned QEMU checkout path supplied via CI/env/CLI** (`QEMU_CHECKOUT` or `--qemu-src`) — never a
     hard-coded developer filesystem path in scripts, generator or manifest; CI obtains a checkout at the
     manifest's `qemu_compat.baseline_commit` (or the recorded QWP commit when the generated header is added),
     verifies the checkout commit matches, and fails with a clear message if the path/env is unset or the
     commit mismatches;
  2. regeneration of both headers to a temp directory and byte-diff against the checked-in SystemC header and
     the pinned QEMU checkout's `include/hw/arm/autovsoc/autovsoc-v1-map.h` (when present; QWP-1 adds it);
  3. numeric cross-check against the pinned checkout's `include/hw/arm/autovsoc/autovsoc-v1.h`
     (`qemu_compat.qemu_constants_header`, relative path) and legacy `DeviceMap`;
  4. verification of manifest/schema/version/hash and rejection of unknown/newer schema versions, unresolved
     region IDs, duplicate `mmio_base`/`mmio_size` in `ip_manifest.json`, or stale generated artifacts.
  Any drift fails the build/test with a deterministic diff; all generator/script paths are repo-relative or
  supplied via env/CLI.
- **DRAM reconciliation:** QEMU `AUTOVSOC_V1_DEFAULT_DRAM_SIZE` is 1 GiB; the manifest records the actual
  machine RAM size (default 1 GiB, or explicitly `-m 512M` in QEMU launch and recorded in the manifest).
  Cosim startup/run manifest validates QEMU launch size equals manifest; never silently assume 512 MiB while
  QEMU has 1 GiB.
- **Backend capability reconciliation:** manifest records backend capability/address limit for QEMU-backed
  regions; currently `RemoteMemory`/`QemuRamBackend` supports only `<4 GiB`. Config/manifest validation rejects
  or explicitly flags a QEMU-backed region/DMA aperture above that capability; 64-bit internal interfaces do
  not imply >4 GiB backend support without a separately proven backend/transport extension.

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
  guest-visible feature that needs it (QWP-1 is mandatory for the SMMU guest MMIO window in Phase 5.5, QWP-4
  is mandatory for the migrated/pre-translated DMA path in Phase 3/5.5; QWP-2/3 only for their specific
  optional features).

## 8. Plan-level traceability and acceptance map

| Review item | Authoritative plan section | Acceptance / traceability |
|---|---|---|
| Phase 0 / QEMU source-change boundary | §1.7 QWP; `08` review corrections; `09` Phase 1 scope | Phase 0/1 acceptance: zero QEMU source edits; QWP table defines repo/deps/code/qtests/gates; 08/09 tests assert manifest/contracts + explicit `UNSUPPORTED`. |
| Canonical DMA pipeline | §4.2–4.3; `11` review corrections/behavior; `12` ownership/scope | Phase 3/4 tests run the same 9-stage order (master→firewall→IOVA split→translate→PA decode→PA region split→burst split→queue/WRR→target); doc 20/11/12 use identical order; walker direct path range/policy tests in `test_smmu`. |
| Phase 5.5 guest-side execution | `21` scope/harness/acceptance; §1.7 QWP gates | Guest firmware under QEMU TCG performs MMIO/DMA/poll/IRQ/verify; host only boots/collects; non-identity SMMU translation + fault/no-side-effect tests; 19 repeats slice. |
| Owned DMA payload | §4.3; `11` Interfaces/Tasks/Tests | `DmaRequest`/`DmaBurst` use refcounted `DmaPayloadHandle`; enqueue/release/cancel/reset lifetime tests; no raw `uint8_t*` in queued objects. |
| Timing units | `11` Fabric behavior/Tests; §4.4 | Formula `T_fabric_transfer_ns = setup_latency_ns + ceil(burst_bytes * 1e9 / fabric_link_bytes_per_second)`; all timing terms explicitly `_ns` (or `sc_time` conversion documented); timing tests assert units/single-owner/no double count. |
| Address-map manifest method | §1.3, §6; `09` files/tests | One canonical JSON + `tools/socmap_gen.py` → generated SystemC + QEMU headers; manifest/schema version, QEMU compat baseline, content hash, CI diff/regeneration drift test. |
| Dependency graph consistency | §7; phase plan `Depends on` headers | Graph shows Phase 8 depends Phase 7; Phase 9 uses Phase 7; Phase 10 depends 3/4/7, overlaps Phase 9, no Phase 9 dependency; Phase 6 consumes Phase 3 migration. |
| MMU-L1 ABI | `12` MMU-L1 ABI section; §4.3 walker policy | Concrete bit-field table, 40-bit IOVA 3-level indexing, permissions/security/reserved-bit behavior, context registers/invalidations, walker range/access policy; tests cover descriptor/endian/reserved/width/fault; no ARM SMMUv3 compliance claim. |
| MMIO access-width compatibility (P0-1) | §1.1.1; `12` access-width contract; `09` platform tests; `21` guest tests | Explicit 32-bit LOW/HIGH pair contract for new groups; legacy 4-byte-only bridge unchanged; QWP-1 splits 64-bit guest accesses LOW→HIGH; 32-bit and 64-bit guest access tests + unaligned/8/16-bit rejection. |
| Firewall pre/post/target policy separation (P0-2) | §4.2–4.3; `12` firewall scope/tests | Stage 2 pre-translation checks (master/StreamID/security/privilege/access/IOVA ranges only, no PA); stage 6 post-translation PA region/target permissions after decode; stage 9 target memory policy; tests cover each denial with no side effect. |
| SMMU generation/invalidation + StreamID width (P0-3) | `12` context programming sequence/invalidation; §4.3 StreamID width | Mandatory guest sequence write context/page tables → DSB SY → INV_CMD → poll INV_STATUS → DMA; generation increments only on successful SystemC invalidation (CONTEXT/ALL), RANGE removes entries; stale TLB rejected by tag mismatch; 16-bit StreamID consistent across DmaAttributes/StreamTable/INV_CMD/FAULT_STREAM. |
| MMU-L1 register ABI completion (P1-1) | `12` MMU-L1 ABI tables | SMMU_CTRL.ENABLE=0 explicit ABORT; exact SMMU_FAULT_INFO/SMMU_FAULT_STREAM layouts; 32-bit LOW/HIGH MMIO; INV_STATUS error/completion semantics; non-SMMUv3 model. |
| QWP / Phase 5.5 dependency matrix (P1-2) | §1.7 activation/matrix; `21` depends/scope | QWP-1 mandatory for SMMU guest MMIO window; QWP-4 mandatory for pre-translated DMA; QWP-2 only for new IRQ wires (polling allowed); QWP-3 only for CPU execution/reset control (legacy dev90 supported); separate QWP-1/2/3 qtests. |
| Manifest consistency / pinned QEMU checkout (P1-3) | §1.1, §1.3, §6; `09` files/tests | `soc_address_map.json` sole numeric authority; `ip_manifest.json` references `region_id` only (no base/size); CI uses env/CLI-supplied pinned QEMU checkout commit and relative paths, no hard-coded developer paths. |
| QWP-3 power semantics (P1-4) | §1.5, §1.7 QWP-3; `09` control client; `15`/`21` references | SystemC PowerDomainRegistry/Controller owns power state; QWP-3 only CPU execution/reset actions; no POWER_STATE_REQUEST to QEMU; HALT/RESET never reported as power removal/retention unless separately modeled/tested. |

## 9. Final technical consistency decision table (2026-12-31 review)

| Finding | Decision (concise) | Where changed / verified |
|---|---|---|
| **P0-1** MMIO width compatibility | New SystemC groups use explicit 32-bit LOW/HIGH pairs; legacy bridge stays 4-byte-only; QWP-1 generic proxy accepts aligned 32-bit and 64-bit guest accesses, splitting 64-bit LOW→HIGH; little-endian, commit-on-HIGH side effects, LOW-read HIGH snapshot; 8/16-bit/unaligned error; add 32/64 guest tests. | 20 §1.1.1/§1.7 QWP-1; 12 ABI access-width contract/tests; 09 manifest tests; 21 guest tests |
| **P0-2** Firewall policy timing | Pre-translation stage 2 checks master/StreamID/security/privilege/access type/allowed IOVA ranges only; post-translation stage 6 checks physical region/target permissions after PA decode; stage 9 target-specific memory policy; no PA policy before PA exists; 9 stages unchanged. | 20 §4.2–4.3; 12 firewall policy/tests |
| **P0-3** SMMU generation/invalidation | CPU writes to guest RAM are not snooped; mandatory sequence: write records/descriptors → DSB SY → invalidate → poll INV_STATUS → start DMA. CONTEXT/ALL increment context/global generation; RANGE removes matching entries; TLB tags reject stale generation after completion. StreamID is 16-bit everywhere. | 12 context/invalidation/StreamID; 20 §4.3; 11 `DmaAttributes.stream_id` `uint16_t`; 21 guest sequence |
| **P1-1** MMU-L1 register ABI completion | ENABLE=0 = explicit ABORT (`SMMU_DISABLED`), no implicit BYPASS; exact FAULT_INFO reason/access/privilege/security/mode fields; FAULT_STREAM `[15:0]` StreamID, `[31:16]` logical master, `[63:32]` context generation; INV_STATUS BUSY/ERROR/ERROR_CODE and completion semantics; 32-bit pair MMIO; reduced non-SMMUv3 model. | 12 MMU-L1 ABI/register tables/tests |
| **P1-2** QWP/Phase 5.5 dependencies | QWP-1 mandatory for SMMU guest MMIO window; QWP-4 mandatory for pre-translated DMA; QWP-2 mandatory only for new guest-deliverable IRQ wires (poll fault status allowed); QWP-3 mandatory only for SystemC-controlled CPU execution/reset (legacy dev90 supported); separate QWP-1/2/3 tests; no unpassed QWP functionality required. | 20 §1.7 matrix; 21 depends/scope/acceptance |
| **P1-3** Manifest consistency | `soc_address_map.json` sole numeric aperture authority; `ip_manifest.json` references `region_id` only; generator resolves and rejects duplicate base/size; CI checks both generated headers against a pinned QEMU checkout commit via env/CLI path, no hard-coded developer paths. | 20 §1.1/§1.3/§6; 09 files/tests |
| **P1-4** QWP-3 power semantics | SystemC PowerDomainRegistry/Controller owns power domains; QWP-3 controls only QEMU CPU execution/reset/halt/stop/debug snapshot; POWER_STATE_REQUEST routes to SystemC power controller, not QEMU; HALT/RESET never reported as hardware power removal/retention unless separately modeled and tested. | 20 §1.5/§1.7; 09 control client; 15/21 references |

## 10. Supplemental architecture-hardening decision table (final review)

| Item | Decision (concise) | Where changed / verified |
|---|---|---|
| **1. 40-bit address vs 32-bit RemoteMemory** | Internal interfaces stay 64-bit/40-bit model address; `QemuRamBackend` validates each presented segment/backend transaction against `RemoteMemory` `<4 GiB` capability before side effect, explicit `ADDRESS_ERROR`, no truncation, no side effect/bytes within rejected segment; **Option B segment-level partial completion** (earlier valid segments remain committed, `bytes_completed` exact, no rollback; no request-wide preflight guarantee); QEMU RAM >4 GiB requires separately proven backend extension; manifest/config records backend limit and flags/rejects above. | 10 supplementary hardening/design/tests/acceptance; 13 backend constraint/tests; 20 §3/§6; 11 error/partial tests; traceability |
| **2. CPU–DMA cache visibility contract** | Two modes: `simulation` (QEMU backend memory semantics; verify CPU↔DMA visibility) and `hardware_oriented` (non-cacheable mappings or explicit cache clean/invalidate; record ops modeled vs skipped). Required test sequence CPU write source → DMA read/check → DMA write dest → CPU read/verify; `DSB SY` is not cache maintenance; pass is not hardware coherency proof. | 10 supplementary hardening/tests; 20 §3.1; 21 scope/acceptance/run manifest; traceability |
| **3. Timing ownership fabric vs DRAM** | Each latency component single owner: fabric setup/link transfer + queue/WRR = Phase 3; DRAM ACT/PRE/RCD/RP + bank scheduling/queue + DRAM read/write data burst = Phase 5; Remote-Port transport delay not separately modeled (Phase 0 policy). `T_fabric_transfer_ns` uses link bandwidth (NoC/link, not DRAM); `T_target_service_ns` includes DRAM burst once; no double count. | 20 §4.4; 10 target timing; 11 review corrections/timing/tests; 13 ownership/tests; 21 timed check |
| **4. Phase 0 time-sync measurable acceptance** | Acceptance table: causality, monotonicity, deadlock freedom, IRQ status-before-IRQ ordering, timed job progress, repeatability; explicit async worker scenario MMIO START→BUSY→QEMU resumes/polls→SystemC SC_THREAD wakes/DMA→IRQ; if worker cannot progress, async timed jobs fail Phase 0 gate. | 08 review corrections/acceptance; 20 §5; 21 async test; traceability |
| **5. SMMU fault snapshot semantics** | First-fault sticky; first fault latches record/IRQ; later faults increment `SMMU_FAULT_OVERFLOW.LATE_FAULT_COUNT`/`OVERFLOW` without overwriting; reading FAULT_STATUS or FAULT_INFO LOW starts per-requester snapshot epoch copying all fields including `FAULT_OVERFLOW`; W1C clears only global latch/overflow/IRQ and **preserves active per-requester snapshots**; explicit `SMMU_FAULT_RELEASE.RELEASE` or new snapshot epoch releases only that requester; new fault after W1C does not overwrite active snapshots; deterministic same-delta tie-break. | 12 ABI fault/overflow/snapshot/release/tests; 20 §4.3; traceability |
| **6. RANGE invalidation 4 GiB limit** | `SMMU_INV_PAGES` max 1,048,576 pages = 4 GiB per RANGE command; 40-bit IOVA = 1 TiB requires software split into multiple ≤4 GiB RANGE commands; `ALL` remains full-space; >limit returns `BAD_PAGES`, wrap `RANGE_WRAP`; tests cover split and reject. | 12 ABI invalidation/tests; traceability |
| **7a. Context cache invalidation (P0)** | Any optional decoded-context cache must carry global/context generation tags and be invalidated/ignored on CONTEXT/ALL together with TLB; RANGE does not invalidate context cache; generation wrap flushes both; tests verify modified context takes effect only after invalidation. | 12 generation/context cache/tests; 20 §4.3 |
| **7b. DMA quiesce/drain (P1)** | `SMMU_INV_CMD` does not cancel/drain in-flight; mapping change/reclaim sequence: stop new requests → wait `DmaFabric` per-master outstanding/drain=0 → update records + DSB SY → invalidate/poll → restart/reuse; no reuse before drain; tests old-mapping in-flight completion and sentinel unchanged after reclaim. | 11 review corrections/tests; 12 scope/tests; 20 §4.3; traceability |
| **7c. Stage-6 PostTranslationPolicy hook (P1)** | Phase 3 declares/wires named `PostTranslationPolicy` hook at stage 6 after PA decode/before region-target split with default ALLOW; Phase 4 replaces implementation; stage order/observer tests; no PA policy before PA. | 11 files/tasks/tests/acceptance; 20 §4.2–4.3; 12 firewall policy/tests |
| **7d. Multi-CPU/incomplete LOW/HIGH pairs (P1)** | Staging/snapshot per `(requester_id, register)`; `requester_id` transport defined in §1.1.2 (`CAP_BUSACCESS_EXT_REQUESTER_ID=5`, QEMU `MemTxAttrs.requester_id`/vCPU identity, legacy fallback 0); 64-bit pair same requester serialized/carrying same ID; different CPUs isolated; incomplete LOW discarded with no side effect; HIGH without pending LOW = `INCOMPLETE_PAIR` error; per-requester snapshot isolation tests. | 20 §1.1.1–§1.1.2/§1.7 QWP-1; 09 tests; 12 error code/tests; traceability |
| **Mismatches** | Fix `4 KiB/register boundaries` → 4 KiB page boundaries; standardize `rp_device_id`; fixed device ID ranges 100–199 proxy groups, 200–299 control, 300–399 IRQ wires, 400–499 reserved. | 09, 20, 12 references |

## 11. Final P1 closure decision table (commit review of bece376)

| Finding | Resolution | Where changed / verified |
|---|---|---|
| **P1-1 requester_id transport** | 16-bit requester_id distinct from `master_id`/StreamID; QWP-1 derives from `MemTxAttrs.requester_id` (nonzero) else `current_cpu->cpu_index+1` (two APP vCPUs distinct) else 0; HELLO capability `CAP_BUSACCESS_EXT_REQUESTER_ID=5` (requires ext_base) + `rp_pkt_busaccess_ext_requester_id` fields in cosim lib and QEMU fork; legacy v4.x without cap falls back requester 0/no multi-CPU claim; split LOW/HIGH pair preserves same requester_id and order; QWP-1 qtest covers capability present/absent, distinct APP vCPU IDs, split-pair same ID, master_id unaffected. | 20 §1.1.2/§1.7 QWP-1; 09/12/21 references; traceability |
| **P1-2 fault snapshot lifecycle** | Snapshot per requester with epoch (`SMMU_FAULT_SNAPSHOT` epoch/VALID) + explicit release (`SMMU_FAULT_RELEASE`); LOW STATUS/INFO starts new epoch copying INFO/IOVA/PA/STREAM/**OVERFLOW**; W1C clears only global latch/overflow/IRQ and never clears active snapshots; new fault after W1C doesn't overwrite snapshots; test CPU0 snapshot A + CPU1 W1C + fault B + CPU0 completes A + release sees B. | 12 ABI table/fault snapshot/registers/tests/acceptance; 20 §4.3/§10; traceability |
| **P1-3 range rejection vs partial completion** | **Option B segment-level partial completion:** `QemuRamBackend` validates each presented segment/backend transaction before side effect (rejected segment: no truncation, no side effect/bytes); earlier valid committed segments of same logical request remain committed (no rollback), `bytes_completed`/bursts exact, fabric stops further segments on first fault; no request-wide preflight required. | 10 supplementary/design/tests/acceptance; 11 error/partial tests; 13 backend constraint; 20 §3/§10; traceability |
| **Consistency A QWP test split** | §1.6 aligned with §1.7: QWP-1 qtest covers generic proxy/ID/version/32-64-bit/requester/incomplete-pair/reset/IP-local IRQ status/W1C MMIO; QWP-2 owns new IRQ wire delivery; QWP-3 owns CPU execution/reset control; legacy dev 90 reset and legacy dev 500 IRQ need no QWP-2/3; manifest qtest_group records owning QWP. | 20 §1.6/§1.7 |
| **Consistency B fault overflow traceability** | §4.3 summary lists `FAULT_OVERFLOW` in snapshot set and updated W1C/snapshot lifecycle, matching doc 12. | 20 §4.3; 12 |
