# Verification traceability summary (Phase 11)

This page maps the hybrid spec areas to executed evidence. Detailed release
results and limitations are recorded in `hybrid-final-report.md`,
`release-manifest.md` and `unsupported-features.md`.

| Spec area | Requirement (summary) | Evidence | Plan |
|---|---|---|---|
| §1.1–1.3 | Legacy device/Master ID/Remote-Port ABI preserved | `test_common`, QEMU 37 legacy qtests, `test_manifest_drift`, `docs/register-maps/*` | 08–11 |
| §2.5–2.6, §14.5 | QEMU/SystemC boundary, real guest execution, memory DMA route | QWP-1/QWP-4 qtests, `firmware/hybrid_slice`, `tests/e2e/test_hybrid_slice.py`, `phase5.5-report.md` | 20, 21 |
| §3.1 | Cache visibility modes/no hardware coherency claim | Phase 5.5 simulation run manifest; `test_memory`; `docs/architecture/memory-ownership.md` | 10, 21 |
| §4.1–4.3 | MMIO/register policies, IP job/reset/IRQ semantics | `test_common`, `test_isp`, `test_ldc`, `test_sip`, `test_secure` | legacy |
| §5–§7 | MMIO validation, DMA channel/ranges, timing/reset profiles | `test_common`, `test_memory`, `test_dram`, `test_system_control`, Phase 5.5 timed/reset run | 09–13, 15, 21 |
| §8.1/§8.4 | Camera/CSI/video SRAM reduced scope, CSI→ISP→LDC→display golden | `test_camera_pipeline` (incl. DPU golden), `test_display` | 14, 16 |
| §8.3/§8.5 | NPU/GPU/DPU/Codec/DSC/eDP/SLC reduced ops/errors | `test_npu`, `test_display` | 16 |
| §8.7/§8.10 | PCIe/UFS/Ethernet/CAN/PTP/peripherals reduced models | `test_hsio`, `test_peripheral` | 18 |
| §8.8/§8.12/§9 | System control clock/reset/power/PLL/MHU/IRQ/timestamp/DMAC | `test_system_control`, `test_platform`, QEMU reset/IRQ qtests | 15 |
| §8.11/§3.2/§3.4 | SAIL DCLS/Monitor/abstract peer + SCP power/MHU/PVT | `test_sail`, `test_scp` | 17 |
| §10–§12 | ISP/LDC/SIP/BootCtrl/OTP behavior, layer separation | `test_isp`/`test_ldc`/`test_sip`/`test_secure`, QEMU HSM/ISP/LDC/BootCtrl qtests | legacy |
| §13–§18 | Deterministic tests, trace safety, build/acceptance | all 19 standalone binaries, QEMU 41/41, e2e `--repeat 15` deterministic; `hybrid-final-report.md` | 19 |
| Plan 20 §1.7 | QWP gate matrix and ownership | `qwp1-smmu-mmio`, `qwp1-cap-off-fallback`, `qwp4-pretranslated-dma`, `phase5.5-report.md` | 20, 21 |
| Plan 21 | Phase 5.5 bootable vertical slice acceptance | guest functional + timed/reset `SLICE_RESULT PASS`, run manifest, QWP evidence | 21 |
