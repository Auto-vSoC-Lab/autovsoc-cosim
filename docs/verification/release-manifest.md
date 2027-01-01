# Release manifest (Phase 11)

Status: released reduced hybrid model documentation (2027-01-01).

| Field | Value |
|---|---|
| Model | Auto-vSoC v1 hybrid SystemC/QEMU reduced model |
| Cosim repository | `Auto-vSoC-Lab/autovsoc-cosim` branch `feature/hybrid-soc-phase2` |
| Implementation commit | `5e4036579a9119f8d8b23063c55779716e6593f4` (Phases 0–10; Phase 11 docs commit follows) |
| Phase 11 docs commit | `a4cac5ac9dbfe492193139a1bd7b2ed529cefe75` (follows `5e4036579a9119f8d8b23063c55779716e6593f4`) |
| QEMU fork repository | `Auto-vSoC-Lab/qemu` branch `feature/autovsoc-v1` |
| QEMU commit | `d28fa82a10cfe7d23ec61f3dc7dff5e62bd8826e` (baseline `2187f4bf45a9c68fbcbe7d5dbbf827d96d5758b4` + QWP-1/QWP-4 + guest sysctrl domain CPU-reset race fix) |
| QEMU executable/version | `qemu-system-aarch64`, `11.2.50 (v11.2.0-371-gd28fa82a10)` |
| QWP commits enabled | QWP-1 + QWP-4 = `23090de879d4a3f96c4ae5e1c129612d643dd7d1` (in final QEMU HEAD `d28fa82a10cfe7d23ec61f3dc7dff5e62bd8826e`); QWP-2/QWP-3 not implemented/not required |
| Remote-Port fork submodule | `https://github.com/Auto-vSoC-Lab/libsystemctlm-soc.git` (`third_party/libsystemctlm-soc`) commit `75ca81c2f67b392b4346306b381c0ff5c2a7597e` |
| SystemC | 2.3.4-Accellera (TLM 2.0) |
| Compiler | GCC/g++ 13.3.0 (Ubuntu 24.04), C++17; AArch64 firmware GCC 13.3.1 |
| Host OS / arch | Windows 10 x64 host + WSL Ubuntu 24.04 x86_64 build/test environment |
| SoC preset / profile | `compact`; `functional` and `timed` profiles exercised |
| CPU backend manifest | QEMU TCG: 2× Cortex-A720AE (EL3→NS EL1 guest firmware), 2× Cortex-R52, 2× Cortex-M85; gaps: no PACBTI/cache model, flat SRAM vs 64+64 KiB TCM target, no vendor fidelity |
| CPU memory mode | `qemu_direct` (CPU RAM/fetch bypasses SystemC; documented) |
| SMMU owner/profile | SystemC reduced MMU-L1 guest MMIO `0x22300000` SMMU owner after guest programs it; legacy QEMU SMMUv3/DMA-fabric route only as pre-activation compatibility for legacy qtests; QWP-4 direct master_id=0 route after activation |
| Memory backing owner | QEMU RAM via `QemuRamBackend` over `RemoteMemory` dev20; DRAM front-end `DramController`; 4 GiB backend limit enforced |
| Cache visibility | `simulation`; cache-maintenance modeled = none (skipped/assumed simulation semantics); no hardware coherency claim |
| Enabled subsystems | Legacy HSM/SIP, TRNG, SecDebug, BootCtrl, ISP, LDC; SystemC SMMU guest MMIO; MemoryService/DMA fabric/firewall/SystemMMU/DRAM; Phase 6 camera/CSI/video SRAM (test-only); Phase 7 clock/reset/power/PLL/MHU/IRQ/timestamp/DMAC; Phase 8 NPU/GPU/DPU/Codec/DSC/eDP/SLC (test-only); Phase 9 SAIL/SCP (test-only); Phase 10 PCIe/UFS/Ethernet/CAN/PTP/peripherals (test-only) |
| Unsupported features | See `docs/verification/unsupported-features.md` (QWP-2/3/5, full SMMUv3, hardware coherency, vendor IP/analog/cycle fidelity, DCLS Level 2, etc.) |
| Known transaction bypasses | CPU direct RAM/fetch (`qemu_direct`); legacy master 2/3 route only before guest SMMU activation; test-only Phase 6–10 models not guest-visible |
| Trace config | disabled by default (`AUTOVSOC_TRACE` opt-in; no secret/payload dumps) |
| Address-map manifest | `configs/soc_address_map.json`, schema-version 1, manifest-version 1, SHA-256 `f9ff207eb32c06eecd0542530ba03ae5491d5bf8837743a3e1ca77cd25eb8822` |
| Firmware hash | `firmware/hybrid_slice/build/fw.bin`, SHA-256 `9992e26086faaa79056eb09f57ac739d7f4ccd5a918ca8ed7e4e536e78f0b4c0` |
| Test commands | `make clean && make -j4 test`; QEMU qtest run with `QTEST_QEMU_BINARY`/`AUTOVSOC_SC_BIN`; `python3 tests/e2e/test_hybrid_slice.py`; `python3 tools/socmap_gen.py --check` |
| Test results | 19/19 standalone binaries pass; QEMU 40/40 qtests pass; Phase 5.5 e2e functional/timed PASS with 2 deterministic runs each plus 15/15 repeated-run stress after the QEMU reset-race fix; details in `hybrid-final-report.md` |
| Phase 5.5 result | PASS (QWP-1 + QWP-4; real AArch64 guest TCG; functional + timed/reset) |
| Time-sync policy/evidence | Phase 0 non-blocking socket policy + Phase 5.5 async timed worker progress evidence; QEMU/SystemC independent time domains, no synchronized global-time claim |
| Device ownership table | `docs/architecture/ownership-matrix.md`, `dma-routing-ownership.md`, `memory-ownership.md`; QEMU native owners unchanged; Phase 6–10 test-only apertures unmapped |
| Address-map manifest hash | `f9ff207eb32c06eecd0542530ba03ae5491d5bf8837743a3e1ca77cd25eb8822` |
| D3 routing evidence | `docs/verification/phase5.5-report.md` + QEMU qtest `qwp4-pretranslated-dma` |
