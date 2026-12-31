# Ownership matrix (Phase 0 baseline)

Status: Phase 0 ownership freeze (2027-01-01). Rule: one authoritative owner per device/window/state; the
Remote-Port bridge carries transactions only and owns no hardware state.

| Subsystem / block | Current owner | Target hybrid owner | Migration / gate |
|---|---|---|---|
| CPU execution, architectural state (APP/SAIL/SEC/SCP) | QEMU (`autovsoc-v1`) | QEMU | Never migrated; SystemC controls only via QWP-3 execution/reset endpoint. |
| DRAM/SRAM/ROM backing | QEMU | QEMU (backed by `QemuRamBackend` view for SystemC DMA) | No duplicate backing; `RemoteMemory` limit <4 GiB until separately extended. |
| Boot ROM image | QEMU | QEMU (SystemC adapter view only) | No second image; writes rejected. |
| HSM/SIP, TRNG, SecDebug, BootCtrl | SystemC (legacy dev 1–4) | SystemC | ABI frozen; existing dev 1–4. |
| ISP, LDC | SystemC (legacy dev 5–6) | SystemC | ABI frozen; Phase 3 fabric migration internal only. |
| GICv3 / NVIC / legacy IRQ wires | QEMU + SystemC legacy dev 500 | QEMU GIC/NVIC; SystemC IRQ router via legacy wires/new QWP-2 wires | No duplicate GIC owner; new wires require QWP-2. |
| Sysctrl, mailbox, OTP, PL080 DMA, CAN/ETH/I2C/SPI/GPIO/timers/WDT | QEMU | QEMU until explicit coordinated owner transfer | Target plan Phase 6–10; one owner at a time; no shadow state. |
| QEMU CSI / DPU | QEMU | SystemC target for camera/NPU-display phases | QEMU removal/disable + qtests or non-conflicting test aperture required first. |
| QEMU DMA fabric / SMMUv3 POC | QEMU | SystemC DmaFabric/SystemMmu for migrated/new SystemC streams | QWP-4 pre-translated route before migration; legacy QEMU path remains QEMU-owned. |
| New SystemC system/video/NPU/display/SRAM blocks | — | SystemC | Hardware-local/DMA-only by default; CPU visibility requires explicit QEMU memory proxy (QWP-5 deferred). |
| Clock/reset/power/MHU/global timestamp/IRQ router | QEMU (partial) / SystemC legacy reset | Phase 7 single SystemC owner; QEMU execution/reset control separate | No duplicate owner; QWP-3 only execution/reset actions, power domains stay SystemC-owned. |
| Reset/control device 90 | QEMU→SystemC legacy reset | Legacy path retained; SystemC→QEMU reset via QWP-3 only if needed | Legacy dev 90 reset works without QWP-3. |

## Single-owner constraints

- Legacy ABI/device IDs 1–6/20/90/500 and current QEMU/legacy address windows stay exact.
- Spec §7 proposed address-map conflicts are resolved in favour of the actual QEMU/legacy map
  (`07-hybrid-soc-overview.md` §4); new windows must be validated free in `SocAddressMap`.
- Ownership transfer of any QEMU-owned window requires a coordinated QEMU-fork patch + updated qtests and a
  single recorded owner; unproven SystemC replacements remain test-only/hardware-local.
