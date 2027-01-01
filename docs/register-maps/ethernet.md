# Ethernet MAC / SGMII register/interface map (Phase 10, hardware-local/test-only)

QEMU remains owner of LAN9118 at `0x2020_0000`; test aperture `hsio_sc`
unmapped. Model (`EthernetMac`): one MAC, speed 100/1000 Mbps validation,
protocol-level SGMII link up/down, TX/RX descriptor rings with ownership/
complete/status, frame-buffer DMA via shared fabric master 10 / StreamID
0x090, bounded frame 16 KiB, TX peer callback + RX injection into guest-memory
descriptor ring, counters (tx/rx/errors/overflow/link-down), done/error IRQ
W1C, reset; PTP `PtpClock` associates TX/RX frame IDs with Phase 7
GlobalTimestamp monotonic ns (no host wall clock). Link-down/descriptor/DMA/
frame errors are explicit; no TAP/socket/analog SGMII mandatory dependency.
