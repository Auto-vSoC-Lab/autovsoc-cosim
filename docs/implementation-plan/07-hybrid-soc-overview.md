# Auto-vSoC Hybrid SoC — milestone overview and audit

Status: architecture feasibility audit complete (2026-12-31); Phase 0 documentation deliverables and Phase 1
platform skeleton planned; Phase 2+ not authorized
Controlling spec: `promts/autovsoc_hybrid_soc_hw_spec_v1.0.md` (v1.0.0-draft)
Repository: `D:\Auto-vSoC-Lab\autovsoc-cosim`
Baseline branch: `feature/ip-centric-ip-subsystems` @ `45704fca9535826d14c42fcc9ae25e5304a937b2`
Previous milestone: IP-centric ISP/LDC/SIP refactor (merged via PR #1), implemented; completed plan files removed.

**Revised architecture plan (2026-12-31 review corrections):** see
`20-hybrid-soc-integration-contracts.md` for the generic QEMU↔SystemC integration contract, memory
ownership/accessibility matrix, DMA/SMMU routing ownership, time-sync feasibility, address-map manifest,
and revised dependency graph; see `21-hybrid-soc-phase5.5-bootable-slice.md` for the mandatory bootable
vertical-slice gate after Phase 5. Phase 2+ implementation remains unauthorized until this revision is
reviewed; only Phase 0/Phase 1 are authorized after acceptance.

## 1. Audit baseline

| Item | Observed |
|---|---|
| cosim branch / HEAD | `feature/ip-centric-ip-subsystems` / `45704fca...`; `origin` identical; working tree clean |
| QEMU source | `/home/duoq/autovsoc-src`, branch `feature/autovsoc-v1`, HEAD `2187f4bf45a9c68fbcbe7d5dbbf827d96d5758b4`, clean |
| QEMU source describe | `v11.2.0-369-g2187f4bf45` |
| QEMU built binary | `/home/duoq/autovsoc-build/qemu-system-aarch64`, `11.2.50 (v11.2.0-368-gb39a05ad79-dirty)` — **stale/dirty provenance** vs source HEAD; rebuild required before Phase 0 sign-off |
| SystemC / compiler | SystemC 2.3.4-Accellera, GCC 13.3.0, C++17 |
| Existing verification | 5 standalone test binaries pass; 37/37 `autovsoc-v1` qtests pass (with caveat on QEMU binary provenance) |

## 2. Ownership and memory-path audit summary

Current QEMU machine `autovsoc-v1` (source `hw/arm/autovsoc-v1.c`, `hw/arm/autovsoc/*.c`,
`include/hw/arm/autovsoc/autovsoc-v1.h`):

- 6 CPUs in one QEMU process: 2× `cortex-a720ae` in `autovsoc-dsu120ae` (APP + GICv3), 2× `cortex-r52` in
  `autovsoc-safety-island` (SAIL + GICv3), 1× `cortex-m85` in each of two `autovsoc-m85-domain` objects
  (SCP and Security, each armv7m + NVIC).
- QEMU owns memory backing: DRAM `0x8000_0000` (default 1 GiB), Boot ROM `0x0000_0000`, APP/Safety/SCP/SEC SRAM
  (`0x0100_0000`, `0x0200_0000`, `0x0300_0000`, `0x0400_0000`), SEC Boot ROM `0x0420_0000`.
- QEMU owns current native devices: GICv3 (AP `0x1100_0000`, safety `0x1300_0000`), PL080 DMA `0x2100_0000`,
  UART/I2C/SPI/GPIO/timers/WDT, CANFD `0x2010_0000`, LAN9118 ETH `0x2020_0000`, mailbox, sysctrl `0x1000_0000`,
  OTP `0x2410_0000`, DMA fabric `0x2085_0000`, SMMUv3 `0x1200_0000` (platform-master POC), PCIe GPEX
  `0x3000_0000`/`0x4000_0000`/`0x5000_0000`, CSI `0x2200_0000`, DPU `0x2300_0000`.
- SystemC owns six Remote-Port proxy targets only: HSM/SIP dev 1 `0x2400_0000`, TRNG dev 2 `0x2420_0000`,
  SecDebug dev 3 `0x2430_0000`, BootCtrl dev 4 `0x1000_8000`, ISP dev 5 `0x2210_0000`,
  LDC dev 6 `0x2220_0000`; plus IRQ wires dev 500 (8 lines), reset/control dev 90, memory dev 20.

**Memory paths (evidence in QEMU source):**

- CPU instruction fetch and data load/store to DRAM/SRAM/Boot ROM use QEMU TCG over QEMU MemoryRegions
  (`machine->ram` added to `sysmem` at `hw/arm/autovsoc-v1.c:98`; CPU memory views alias `sysmem` in the DSU/safety/
  M85 domain files). There is **no** CPU RAM/fetch interception hook.
- CPU MMIO to the six SystemC IPs goes through `autovsoc-rport-proxy` MemoryRegionOps (blocking Remote-Port txn).
- SystemC DMA uses Remote-Port device 20 (`RemoteMemory`/`MasterSecureMemory`): master 0 → QEMU
  `address_space_memory`; master 2/3 → `master_as` map → QEMU DMA-fabric master AddressSpace → SMMUv3 platform
  master POC (fixed StreamID = fabric master id).
- CPU accesses to QEMU-native devices are QEMU-local; no SystemC visibility.
- SystemC IRQ → QEMU: 8 wires mapped to SEC NVIC/AP GIC/split-IRQ fan-out in `autovsoc-v1-soc.c:545-590`.

**Decision D0 (Phase 0/1 memory mode):** `qemu_direct` — CPU RAM traffic bypasses SystemC and is recorded as
bypassed in effective config/manifest. `cpu_data_bridge`/`all_access_bridge`/`architectural_fabric` are gated
until a QEMU/TLM memory-backend prototype (or TLM-native ISS) is separately validated.

## 3. CPU backend feasibility summary

| Domain | QEMU model / backend | Cores | Evidence | Known gaps / manifest notes |
|---|---|---:|---|---|
| APP | `cortex-a720ae` TCG (`target/arm/tcg/cpu64.c`) | 2 | `machine-init` enumerates 2× `cortex-a720ae-arm-cpu`; `cpu-probe` writes `0xb0/0xb1` and reads DRAM | Not vendor-certified; hardcoded IDs; source comments: `SCTLR_EL3` copied from A710, PMUv3p5 vs PMUv3p7; SVE 128-bit; no DSU/CMN internals |
| SAIL | `cortex-r52` TCG (`target/arm/tcg/cpu32.c`) | 2 | `machine-init` enumerates 2× `cortex-r52-arm-cpu`; `cpu-probe` writes `0x52/0x53` | Fork has distinct R52 model (not R5), TCG behavioral; no vendor TRM validation; no DCLS/lockstep hardware |
| Security | `cortex-m85` TCG via armv7m + NVIC | 1 | `cpu-probe` SEC path writes `0x86`; `machine-init` verifies armv7m/NVIC objects | PACBTI not implemented (reported no-PACBTI); caches not implemented (`CLIDR=0`); flat 1 MiB SRAM, not 64+64 KiB ITCM/DTCM |
| SCP | `cortex-m85` TCG via armv7m + NVIC | 1 | `cpu-probe` writes `0x85`; `m85-irq` qtest passes | Same M85 caveats; mailbox is QEMU device; no SystemC power/clock/PLL/PVT yet |

All domains run in one QEMU process; `autovsoc-v1` fixes CPU count to 6 (`min_cpus=max_cpus=6`). Compact profile
matches 2 APP + 2 SAIL + 1 Security + 1 SCP. No multi-QEMU process/time coordinator currently exists.

## 4. Address-map conflict finding (must resolve in Phase 1)

Spec §7 proposed map is a proposal only and conflicts with the actual QEMU machine map; `SocAddressMap` must
preserve current QEMU/DeviceMap bases unless a coordinated ABI change is approved:

| Block | Actual QEMU | Spec §7 proposal | Conflict |
|---|---:|---:|---|
| System Control | `0x1000_0000` | `0x2000_0000` | QEMU UART0 at `0x2000_0000` |
| INTC/GIC | AP `0x1100_0000`, safety `0x1300_0000` | `0x2010_0000` | QEMU CANFD at `0x2010_0000` |
| System DMAC | QEMU PL080 `0x2100_0000` | `0x2100_0000` | occupied by PL080 |
| SMMU | `0x1200_0000` | `0x2120_0000` | different from existing SMMU |
| DPU | `0x2300_0000` | `0x2320_0000` | moves existing DPU |
| Primary/System SRAM | GPEX ECAM `0x4000_0000` | System SRAM `0x4000_0000` | overlaps GPEX ECAM |
| PCIe GPEX | `0x3000_0000` / `0x4000_0000` / `0x5000_0000` | `0x2500_0000` | proposal conflicts with existing map |
| DRAM | default 1 GiB | 512 MiB | size mismatch (model default) |

Phase 1 will seed `SocAddressMap` from the actual QEMU constants + legacy `DeviceMap`, keep legacy windows exact,
and treat new subsystem windows as future migrations.

## 5. Roadmap (spec §16)

| Phase | Scope | Status |
|---:|---|---|
| 0 | Feasibility/architecture freeze, CPU matrix, boundary doc, QEMU rebuild/evidence | Audit complete; in-repo docs + rebuilt-QEMU evidence pending (`08-hybrid-soc-phase0-feasibility.md`) |
| 1 | Platform skeleton: config schema/presets, address map, device/master/clock/reset/power/IRQ registries, ProcessorDomain, AutoVSocTop, validation/tests | Planned (`09-hybrid-soc-phase1-platform.md`) |
| 2 | MemoryService, SparseMemory, QemuRamBackend, memory targets | Not authorized; gated on Phase 1 |
| 3 | Shared DMA fabric (DmaInitiator/BurstSplitter/WRR/queue/timing) + ISP/LDC/SIP migration | Not authorized |
| 4 | System MMU L1 + security firewall (MMU-L1 programming model/no double translation) | Not authorized |
| 5 | DRAM controller/timing | Not authorized |
| 5.5 | Bootable Hybrid SoC Vertical Slice (real QEMU firmware + SystemC MMIO/IRQ/DMA; must-pass gate) | Not authorized (`21-hybrid-soc-phase5.5-bootable-slice.md`) |
| 6 | Camera pipeline (CSI/camera/deserializer/video SRAM) — ISP/LDC/SIP already migrated in Phase 3 | Not authorized |
| 7 | System control infrastructure: clock/reset/power/MHU/IRQ/timestamp/system DMAC (single owner) | Not authorized |
| 8 | NPU + display/media | Not authorized |
| 9 | SAIL + SCP (uses Phase 7 MHU/clock/reset; SAIL CAN/Eth abstract peer) | Not authorized |
| 10 | High-speed IO + remaining peripherals (CAN/Ethernet first, then PCIe/UFS; may overlap Phase 9) | Not authorized |
| 11 | Full verification/performance | Not authorized |

## 6. Non-negotiable guardrails for all hybrid phases

1. QEMU owns CPU instruction execution/architectural state; SystemC owns modeled SoC hardware; bridge is
   transport only — no duplicate authoritative state.
2. Namespaces remain distinct: `logical_master_id` (spec 0..14), `stream_id` (model defaults; e.g. ISP 0x010,
   LDC 0x011), and `qemu_remote_port_master_id` (legacy 0/2/3). Never alias them.
3. Preserve legacy Auto-vSoC MMIO ABI, device IDs, register offsets, IRQ wiring and Functional behavior; no silent
   conversion of unsupported operations to success.
4. SystemC Fabric owns contention/timing once introduced; no per-IP `dma_delay()` plus fabric timing double count.
5. No cycle-accuracy/coherency/vendor-fidelity claims; CPU capability manifest records exact gaps (TCG, PACBTI,
   PMU, DSU/CMN, memory bypass).
6. Compact profile reductions preserve subsystem presence/programming model; stubs return explicit errors.
7. Every configurable parameter has range checks, defaults, docs and tests; trace never emits secrets.

## 7. Plan files

- `07-hybrid-soc-overview.md` (this file) — audit summary, ownership/CPU/memory decisions, roadmap
- `08-hybrid-soc-phase0-feasibility.md` — Phase 0 tasks, docs deliverables, QEMU rebuild evidence
- `09-hybrid-soc-phase1-platform.md` — Phase 1 platform skeleton, files, validation rules, tests
- `10-hybrid-soc-phase2-memory-service.md` — Phase 2 MemoryTarget/SparseMemory/QemuRamBackend/MemoryService
- `11-hybrid-soc-phase3-dma-fabric.md` — Phase 3 shared DMA fabric, burst splitter, WRR, quotas, legacy adapter
- `12-hybrid-soc-phase4-smmu-firewall.md` — Phase 4 System MMU L1 + security firewall + fault model
- `13-hybrid-soc-phase5-dram-controller.md` — Phase 5 DRAM controller/timing/arbitration
- `14-hybrid-soc-phase6-core-ip-camera.md` — Phase 6 camera/CSI pipeline + RAW12 boundary/proxy/owner gate
  (ISP/LDC/SIP fabric migration completes in Phase 3)
- `15-hybrid-soc-phase7-system-control-mhu-irq.md` — Phase 7 clock/reset/power/MHU/IRQ/timestamp/system DMAC
- `16-hybrid-soc-phase8-npu-display.md` — Phase 8 NPU + GPU/DPU/Codec/DSC/eDP/SLC
- `17-hybrid-soc-phase9-sail-scp.md` — Phase 9 SAIL DCLS/Safety Monitor + SCP MHU/power/clock/PVT
- `18-hybrid-soc-phase10-hsio-peripherals.md` — Phase 10 PCIe/UFS/Ethernet/CAN/PTP + peripherals
- `19-hybrid-soc-phase11-verification.md` — Phase 11 full verification, performance tuning, release manifest
- `20-hybrid-soc-integration-contracts.md` — QEMU↔SystemC integration contract, memory/DMA/SMMU ownership,
  time-sync feasibility, address-map manifest, revised dependency graph
- `21-hybrid-soc-phase5.5-bootable-slice.md` — mandatory bootable hybrid vertical slice after Phase 5

**Authorization state:** only Phase 0 documentation/evidence and Phase 1 platform skeleton are authorized now;
Phase 2–11 plans are detailed roadmaps gated on prior phase acceptance and user review.
