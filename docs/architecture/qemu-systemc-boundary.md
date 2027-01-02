# QEMU–SystemC boundary and integration boundary (Phase 0)

Status: Phase 0 boundary freeze (2027-01-01). Baseline: QEMU `feature/autovsoc-v1` @
`2187f4bf45a9c68fbcbe7d5dbbf827d96d5758b4`; cosim `origin/main` (`86737ec`) plus the Hybrid SoC implementation baseline.

## Ownership and memory paths

- **QEMU owns** CPU instruction execution/architectural state, memory backing, and current native devices:
  DRAM `0x8000_0000` (default 1 GiB), Boot ROM `0x0000_0000`, APP/Safety/SCP/SEC SRAMs (`0x0100_0000`,
  `0x0200_0000`, `0x0300_0000`, `0x0400_0000`) and SEC Boot ROM `0x0420_0000`; GICv3, PL080 DMA, UART/I2C/SPI/
  GPIO/timers/WDT, CANFD, LAN9118 Ethernet, mailbox, sysctrl, OTP, DMA fabric, SMMUv3 POC, GPEX PCIe, QEMU CSI,
  QEMU DPU.
- **SystemC owns** the six legacy Remote-Port proxy targets: HSM/SIP dev 1 `0x2400_0000`, TRNG dev 2
  `0x2420_0000`, SecDebug dev 3 `0x2430_0000`, BootCtrl dev 4 `0x1000_8000`, ISP dev 5 `0x2210_0000`,
  LDC dev 6 `0x2220_0000`, plus memory dev 20, reset/control dev 90, legacy IRQ wires dev 500 (8 lines).
- **CPU memory path:** QEMU TCG instruction fetch/load/store goes directly to QEMU MemoryRegions
  (`machine->ram` at `0x8000_0000`); there is no CPU RAM/fetch interception into SystemC. Boundary mode is
  **`qemu_direct`**; `cpu_data_bridge`/`all_access_bridge`/`architectural_fabric` are gated and not claimed.
- **SystemC DMA path:** legacy masters 0/2/3 use Remote-Port dev 20; master 2/3 map to QEMU DMA-fabric
  AddressSpaces and QEMU SMMUv3 POC. QWP-4 pre-translated/direct route (`master_id=0` -> QEMU
  `address_space_memory`, no QEMU fabric/SMMU arbitration/translation) is implemented and verified in QEMU
  commit `ee0720727c8ff5ec3513a2de6a62d3997ad86e05` (qtest `qwp4-pretranslated-dma` + Phase 5.5 guest
  firmware; unregistered non-zero master IDs are rejected for RAM and MMIO). The legacy route remains only
  as pre-SMMU-activation compatibility for legacy qtests.
- **Legacy ABI frozen:** QEMU-visible device IDs, MMIO bases/sizes, register offsets, IRQ wires and reset
  behavior remain unchanged. `RegTlmBridge` accepts only 4-byte transfers (`data_length == 4`); new groups use
  the 32-bit LOW/HIGH contract.

## QEMU integration work package (QWP) boundary

Phase 0/1 make **zero QEMU source edits**. QEMU-side changes are separate QWPs in the QEMU fork (repository
`Auto-vSoC-Lab/qemu`, branch `feature/autovsoc-v1`): QWP-1 generic manifest-driven proxy groups + `requester_id`
transport (`CAP_BUSACCESS_EXT_REQUESTER_ID=5`), QWP-2 new IRQ wires/aggregator, QWP-3 CPU execution/reset
control (no power-removal authority), QWP-4 pre-translated/direct DMA route. Each requires its own QEMU commit,
qtest and gate; none exists on the remote yet. New SystemC groups are not guest-visible until their QWP passes.

## Source-verified integration facts

- QEMU Remote-Port peer currently advertises no HELLO capabilities (`hw/misc/autovsoc-rport.c`) and uses
  legacy v4.x busaccess layout; `master_id` in the busaccess body is the DMA routing key, not a CPU identity.
- QEMU stamps busaccess packets with `qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) - clk_base` and replies to
  `RP_CMD_SYNC`; it does not initiate sync requests in the current implementation.
- Cosim top constructs `remoteport_tlm` with `blocking_socket=false` and the default loosely-timed
  synchronizer so SystemC workers can progress while QEMU runs guest code; see
  `docs/architecture/qemu-systemc-time-sync.md` for the measured async-worker progress evidence and clock
  independence limits.
