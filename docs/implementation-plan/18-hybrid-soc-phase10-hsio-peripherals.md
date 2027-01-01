# Hybrid SoC Phase 10 — High-speed IO and remaining peripherals

Status: implemented and verified reduced hardware-local/test-only models (2027-01-01; `build/test_hsio`, `build/test_peripheral`, `docs/ip-specs/{hsio,peripherals}.md`; QEMU owners unchanged)
Depends on: Phase 3 fabric, Phase 4 SMMU/firewall, Phase 7 clock/power/reset/IRQ/timestamp; not Phase 9
Spec: spec §8.7, §8.10, §16 Phase 10, §14.3/14.4

## Review corrections (plan review 2026-12-31)

- **Priority and schedule:** implement CAN and Ethernet (plus PTP/timestamp binding) **before** PCIe and UFS.
  CAN/Ethernet supply the concrete abstract peer transport for SAIL only at the interface level; Phase 10 may
  run in parallel with Phase 9 once Phase 3/4/7 interfaces are stable. There is **no reverse dependency**:
  Phase 10 does not require Phase 9, and Phase 9's SAIL CAN/Ethernet tests work with an abstract peer without
  Phase 10.
- **QEMU proxy integration:** all new SystemC peripherals use the Phase 1 manifest-driven proxy descriptor,
  device-ID allocation namespace, IRQ aggregator/wire contract and control-client interface
  (`20-hybrid-soc-integration-contracts.md` §1). No ad-hoc QEMU proxy placement; new wires/apertures require a
  coordinated QEMU-fork patch + qtest. Unproven devices stay hardware-local/test-only at non-conflicting
  apertures and are not claimed QEMU-visible.
- **Owner migration gate:** QEMU currently owns GPEX PCIe, CANFD, LAN9118 Ethernet, I2C, SPI, GPIO, timers, WDT,
  UART, mailbox/sysctrl. Each device must have exactly one owner recorded in the ownership matrix; moving a
  window from QEMU to SystemC requires coordinated QEMU removal/disable + updated qtests. Until then, keep
  QEMU-owned devices as owners and gate SystemC replacements as test-only; no duplicate at same
  address/state/register/IRQ.
- **Phase 7 infrastructure reuse:** clock/reset/PLL/power/timestamp/IRQ come from Phase 7; Phase 10 does not
  add duplicate global-timer/global-timestamp/reset/PLL blocks. System DMAC/IO-DMAC use Phase 3 fabric/SMMU.
- **Phase 5.5 gate:** Phase 10 starts only after the bootable slice passes; no Phase 6+ work before that gate.

## Goal

Implement reduced transaction-capable PCIe/UFS/Ethernet/CAN/PTP and remaining SystemC peripherals with
DMA via shared fabric/SMMU, explicit errors/timeouts/reset, and no duplicate owner with current QEMU devices.

## Baseline / ownership gate

- Current QEMU owns: PCIe GPEX (`0x3000_0000`, ECAM `0x4000_0000`, PIO `0x5000_0000`, `iommu-testdev`
  endpoint), CANFD `0x2010_0000`, LAN9118 Ethernet `0x2020_0000`, I2C `0x2030_0000`, SPI `0x2040_0000`,
  GPIO `0x2050_0000`, timers `0x2060_0000`..`0x2084_0000`, WDT `0x2070_0000`, UART0/1 `0x2000_0000`/`0x2001_0000`,
  mailbox/sysctrl.
- Target SystemC high-speed/peripheral blocks must be introduced only after an explicit per-device owner
  transfer (coordinated QEMU removal/disable + qtests) or at a non-conflicting test aperture; no duplicate
  implementation of the same register/behavior. Generic QEMU fallback is allowed only with documented reason
  and single owner; QEMU UART/GPIO may remain QEMU-owned per spec.
- All DMA uses registered logical masters/StreamIDs via fabric/SMMU; no private DMA timing or bypass.

## PCIe

- One Root Complex/controller; x1 default, x4 selectable; config space/BAR sufficient for endpoint enumeration;
  DMA through fabric/SMMU; MSI/MSI-X may start simplified; link states Detect/Polling/Configuration/L0/Recovery/
  Disabled; PHY protocol-level only.
- Registers/API: config space access, BAR windows, link status/control, error/status, MSI/MSI-X registers,
  reset; endpoint model `iommu-testdev` equivalent for tests.
- Acceptance: enumerate one endpoint, BAR read/write, DMA transfer, interrupt, link reset and injected error;
  faults never reach memory.

## UFS

- One host controller, one storage image/memory-backed target, queue depth 4 default; basic read/write/flush/
  query/status/reset/error injection; M-PHY link state + throughput/latency abstraction (no analog);
  timeout/abort in extended profile.
- Acceptance: read known image, correct DMA data, propagate storage errors/timeouts, reset.

## Ethernet MAC / SGMII / PTP

- One MAC, TX/RX descriptor rings, frame-buffer DMA, frame/error counters, link up/down, 100/1000 Mbps model
  parameter; host socket/TAP/pcap/in-memory peer; SGMII protocol-level link abstraction.
- PTP: 64-bit global timestamp (Phase 7 authority) capture/compare, associate Ethernet frame TX/RX, monotonic
  across CPU/SystemC domains, no host wall-clock.
- Acceptance: deterministic TX/RX frames, descriptor ownership, DMA/IRQ, link-down, monotonic timestamps.

## CAN

- One CAN-FD-capable abstraction, TX/RX buffers/filters, abstract bit timing, external peer model, error
  counters/bus-off state; no analog bus waveform.
- Acceptance: two nodes exchange frames; filter/error/bus-off tests; reset/recovery.

## Remaining peripherals

- I2C: 1–2 buses, targets, timeout/NACK; SPI: standard bus + Octal-SPI abstraction; GPIO: 32 pins input/output/
  IRQ/pinmux; Watchdog: timeout/window model asks ResetController (never mutates unrelated IPs); Timer:
  SystemC timer uses the Phase 7 global timestamp authority; QEMU CPU architectural timer stays QEMU-owned
  (no duplicate global-time authority); PinMux: function selection + conflict detection; IO-DMAC: 4 channels
  via Phase 3 fabric.
- Requirements: each SystemC peripheral registers MMIO/IRQ/reset/clock/DMA in config; QEMU-native generic
  peripherals documented owner/address; PinMux conflicts detectable; unsupported operations explicit error.

## Files

**Add:**
```text
include/ips/hsio/pcie.h             src/ips/hsio/pcie.cpp
include/ips/hsio/ufs.h              src/ips/hsio/ufs.cpp
include/ips/hsio/ethernet.h         src/ips/hsio/ethernet.cpp
include/ips/hsio/can.h              src/ips/hsio/can.cpp
include/ips/hsio/ptp.h              src/ips/hsio/ptp.cpp
include/ips/peripheral/i2c.h        src/ips/peripheral/i2c.cpp
include/ips/peripheral/spi.h        src/ips/peripheral/spi.cpp
include/ips/peripheral/gpio.h       src/ips/peripheral/gpio.cpp
include/ips/peripheral/watchdog.h   src/ips/peripheral/watchdog.cpp
include/ips/peripheral/timer.h      src/ips/peripheral/timer.cpp
include/ips/peripheral/pinmux.h     src/ips/peripheral/pinmux.cpp
include/ips/peripheral/io_dmac.h    src/ips/peripheral/io_dmac.cpp
tests/hsio/test_hsio.cpp
tests/peripheral/test_peripheral.cpp
docs/register-maps/pcie.md, ufs.md, ethernet.md, can.md, ptp.md, peripherals.md
docs/ip-specs/hsio.md, peripherals.md
```

**Modify:** `soc_config` (link speeds, queue depths, buffer bounds, peer modes), `soc_address_map` (free
ranges/ownership), fabric master registry (`pcie_dma` 9, `ethernet_dma` 10, `ufs_dma` 11, `system_dmac` 8),
Phase 7 timer/global timestamp integration, `AutoVSocTop`, Makefile/tests, docs/traceability. Coordinate any
QEMU GPEX/CAN/ETH/I2C/SPI/GPIO/timer/WDT owner removal as separate QEMU-fork change.

## Tests

- PCIe: enumeration, BAR access, DMA via fabric/SMMU, IRQ/MSI simplified, link states/reset/error injection,
  endpoint error/timeout, fault no-side-effect.
- UFS: known image read, write/flush/query/status/reset, DMA data, timeout/error propagation.
- Ethernet: TX/RX deterministic frames, descriptor ownership, DMA/IRQ, link-down, PTP timestamps monotonic.
- CAN: two-node exchange, filters, error counters/bus-off/recovery.
- PTP: capture/compare association with Ethernet frames, global-time monotonicity.
- Peripherals: I2C ACK/NACK/timeout; SPI/Octal-SPI frame; GPIO/pinmux conflict; WDT reset request through
  ResetController with isolation; Timer/global timestamp consistency; IO-DMAC fabric transfer.
- Existing 5 standalone binaries + QEMU 37/37 pass; no duplicate owner; explicit `UNSUPPORTED` for omitted
  features (e.g. full MSI-X, extended UFS abort, analog PHY).
- Proxy/owner tests: new peripherals validate manifest-driven proxy descriptors/IRQ mapping; QEMU-owned windows
  are not duplicated; gated/test-only devices are labelled and not claimed QEMU-visible; CAN/Ethernet tests
  pass without Phase 9 and Phase 9 abstract peer tests pass without Phase 10.

## Acceptance gate

- Positive and negative interface tests pass; DMA via common fabric/MMU; link/timeout/target errors reported;
  no fake-success stubs; single owner per device/window documented.
- Phase 10 docs/register maps/traceability updated (owner table/proxy manifest entries, CAN/Ethernet first);
  Phase 11 entry ready.

## Risks / TBDs

- Large migration surface: QEMU currently owns PCIe/CAN/ETH/I2C/SPI/GPIO/timers/WDT; owner transfer needs
  coordinated QEMU patches and qtest updates. Until then SystemC models may be unit-test-only/gated, not
  QEMU-visible.
- Vendor PHY/protocol details (PCIe Gen4, M-PHY, SGMII, eDP) are protocol-level abstractions only; no analog
  or exact vendor compliance claims.
- Host socket/TAP/pcap dependencies must stay optional/feature-detected; no mandatory external service.
