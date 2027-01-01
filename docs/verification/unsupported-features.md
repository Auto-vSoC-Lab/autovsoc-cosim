# Unsupported / out-of-scope features (Phase 11 release)

Every item below is either explicitly rejected with an error or documented as
out-of-scope; none is silently reported as success.

| Area | Unsupported / out-of-scope | Behavior / evidence |
|---|---|---|
| QEMU integration | QWP-2 generic IRQ wire expansion; QWP-3 CPU execution/reset control; QWP-5 CPU-visible SystemC memory proxy; new SystemC guest-visible IP groups beyond SMMU `0x22300000` | ControlClient returns `UNSUPPORTED`; IRQ aggregator new wires gated on QWP-2; new Phase 6–10 apertures `cpu_access=none`/test-only, not QEMU-visible |
| SMMU | ARM SMMUv3 descriptor/register compliance; stage-2/substream/ATS/PASID; decoded context cache | Reduced custom MMU-L1 only (`docs/architecture/smmu-contract.md`); explicit `ADDRESS_SIZE`/`DescriptorInvalid` etc.; no context cache |
| Memory / cache | Hardware cache coherency; CPU RAM/fetch interception; >4 GiB RemoteMemory/QemuRamBackend; Option B rollback of prior committed segments | `qemu_direct` documented; cache mode `simulation` (`cache_maintenance_modeled=false`); backend preflight rejects >4 GiB, prior segments remain/partial bytes reported |
| CPU models | Siliconexact A720AE/R52/M85, PACBTI, caches, vendor DCLS lockstep, TCM 64+64 KiB layout, R52/M85 real instruction observation | TCG CPU caveats in `cpu-backend-matrix.md`; DCLS Level 2 `enable_level2_real_cpu()` returns `UNSUPPORTED`, achieved level 1 |
| Camera / ISP | Full ISP pipeline (BLS/DPC/LSC/demosaic/CCM/AE/AWB), YUV formats, file replay source, QEMU CSI owner migration, analog sensor/deserializer/C-PHY | Bounded RAW12 scalar→RGB888 and RGB888 only; unsupported formats return errors; QEMU CSI remains owner; synthetic generator only |
| NPU/display | Vendor NPU/GPU ISA, multi-command concurrency, quantization/calibration, NV12/YUV420 conversion, real video codec bitstream/codec backend, real DSC compression, analog DisplayPort/PHY, hardware coherency for SLC, QEMU DPU owner migration | Reduced op sets only; DPU/Codec/DSC/eDP return explicit `UNSUPPORTED` where unimplemented; SLC counters only; QEMU DPU owner unchanged |
| SAIL/SCP | Vendor lockstep/diagnostic DCLS, R52/M85 CPU control, QEMU safety/SCP SRAM/mailbox/sysctrl migration, SCP TCM split | DCLS Level 1 comparator only; QEMU owners unchanged; `UNSUPPORTED`/gated status explicit |
| HSIO/peripherals | Analog PCIe/UFS-MPHY/SGMII/CAN-PHY; full PCIe config/MSI-X; UFS extended abort; actual UFS flash backend; CAN bit-level waveform/arbitration; PTP servo; host TAP/socket/pcap backend; QEMU GPEX/CAN/ETH/I2C/SPI/GPIO/timer/WDT owner migration | Protocol-level reduced models with explicit errors; QEMU native owners remain single owner; optional backends not required |
| Timing/fidelity | Cycle accuracy, RTL/gate-level, DDR PHY/refresh/ECC, concurrent DRAM bank queue backpressure, silicon clock rates, host wall-clock modeled time, synchronized QEMU/SystemC global clock | Simulation estimates/TBD; synchronous transaction-accurate models; independent time domains disclosed |
| Verification scope | Linux/RTOS driver completeness, multi-QEMU synchronization, full vendor compliance/certification | Out of scope; bare-metal deterministic firmware + unit/qtest evidence only |
