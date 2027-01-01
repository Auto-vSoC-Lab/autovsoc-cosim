# PCIe register/interface map (Phase 10, hardware-local/test-only)

QEMU remains owner of GPEX (`0x3000_0000` ECAM `0x4000_0000` PIO `0x5000_0000`)
and `iommu-testdev`; SystemC PCIe model is not guest-visible; test aperture
`hsio_sc` (`0x22d00000`) is unmapped.

Model (`Pcie`): one root complex, lanes 1 or 4; link states
DETECT/POLLING/CONFIGURATION/L0/RECOVERY/DISABLED with train/error injection/
recover/reset; endpoint config space (offset 0x00 vendor 0x1b36, 0x04 device
0x0001, 0x08 class 0x060000, 0x10/0x14 BAR0 low/high); BAR window 256 bytes
with bounds/error and L0 gating; DMA read/write via shared fabric master 9 /
StreamID 0x080 (explicit LinkDown/DMA errors, no side effect on fault);
simplified 32-vector MSI status/W1C/callback; counters. Unsupported MSI-X,
full config space and analog PHY return explicit errors/limitations.
