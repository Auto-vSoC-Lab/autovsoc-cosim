# High-speed IO internal specification (Phase 10, reduced)

Status: implemented/verified reduced models (2027-01-01), hardware-local/test-only.
QEMU remains owner of GPEX/CANFD/LAN9118/I2C/SPI/GPIO/timers/WDT/UART and all
existing windows/IRQs; no duplicate owner. Test aperture `hsio_sc` is unmapped.
Implementations: `ips/hsio/{pcie,ufs,ethernet,can,ptp}.*`; maps in
`docs/register-maps/{pcie,ufs,ethernet,can,ptp}.md`.

## Scope

- PCIe reduced RC/endpoint: lanes 1/4, link state machine, config/BAR, shared
  fabric DMA master 9, simplified MSI, reset/error injection, no fault side
  effects, explicit unsupported errors.
- UFS host + memory-backed target: queue depth 4, M-PHY link state, read/write/
  flush/query/reset, target error/timeout injection, unsupported extended abort.
- Ethernet MAC/SGMII/PTP: TX/RX descriptors + DMA master 10, in-memory peer
  callback, link up/down, 100/1000 Mbps, counters/IRQ, PTP timestamps from
  Phase 7 GlobalTimestamp.
- CAN/CAN-FD bus/peer: abstract bus, filters, classic/FD frames, overflow,
  TX error counters/bus-off/recovery, reset.
- PTP: monotonic TX/RX frame timestamp association + compare using Phase 7
  timestamp authority only.

## Tests

`tests/hsio/test_hsio.cpp` (`build/test_hsio`): PCIe lanes/link/config/BAR/
fabric DMA/MSI/link error recovery/reset/fault; UFS link gating/read/write/
flush/query/queue-full/error/timeout/unsupported/reset persistence; Ethernet
descriptor TX/RX/DMA/link-down/overflow/IRQ/PTP; CAN two-node exchange/filter/
FD bounds/overflow/bus-off/recovery/detach.

## Limits

- Protocol-level reduced abstractions only; no analog PHY/SGMII/PIPE/M-PHY,
  full PCIe config/MSI-X, storage backend or hardware waveform fidelity. No
  host socket/TAP dependency; no QEMU-visible window migration yet.
