# Requirements-to-tests traceability matrix

Status: implemented (2026-12-31); updated per phase.
Columns: spec reference → requirement/feature → source component → tests → doc → status.

| Spec § | Requirement / feature | Target source component | Test(s) | Doc | Status |
|---|---|---|---|---|---|
| §1.1 | Device IDs/windows/IRQ wires preserved | `cosim_top.cpp`, `infrastructure/device_map.h`, `bridge_tlm.h` | `test_common` device map; QEMU qtests (37/37) incl. `hsm`/`isp`/`ldc`/`video-systemc*` | `docs/architecture/current-state.md`, `docs/register-maps/remote-port.md` | verified |
| §1.2 | DMA master IDs 0/2/3 preserved, not StreamID | `common/dma_master_registry.h`, `RemoteMemory`/`MasterSecureMemory` | `test_common` registry; qtest `platform-smmu`, `dma-fabric`, `video-systemc-pipeline` | `docs/architecture/transport-and-dma.md` | verified |
| §1.3 | Legacy Remote-Port transport boundary unchanged | `bridge_tlm.h` | qtest SystemC suite; `test_common` bridge validation | `docs/register-maps/remote-port.md` | verified |
| §4.1–4.3 | IP interfaces, job state machine, reset/generation safety | `common/ip_state.h`, `irq_controller.h`, `ips/*` job/command controllers | `test_common` generation; `test_isp`/`test_ldc`/`test_sip` BUSY/reset/rejected-busy | `docs/architecture/timing-and-reset.md` | verified |
| §5 | MMIO validation and register policies | `bridge_tlm.h`, `common/register_access.h`, IP register banks | `test_common`: invalid command, null ptr, wrong len, unaligned, out-of-range, UINT64 overflow, byte enable, streaming width, reserved offset, delay, LE 0x11223344 | `docs/register-maps/*.md` | verified |
| §6 | DMA channel: chunking, overflow-safe ranges, error propagation | `common/dma_channel.h`, `dma_master_registry.h`, `common/secure_buffer.h` | `test_common`: null buffer, zero length, subtraction-based 32-bit boundary (addr 2^32, SIZE_MAX/UINT64_MAX), 4096 chunk boundary, mid-transfer error, bytes=completed chunks, delay; SecureBuffer cleanse/move | `docs/architecture/transport-and-dma.md` | verified |
| §7 | Clock config, functional/timed profiles, reset behaviour | `infrastructure/soc_config.h`, `clock_domains.h`, `reset_controller.h`, IP timing models | `test_common` config/reset; `test_isp`/`test_ldc`/`test_sip` timed BUSY/completion time; QEMU functional qtests | `docs/architecture/timing-and-reset.md` | verified |
| §8 | IRQ latch/enable/W1C/level, wire mapping, latch retention | `common/irq_controller.h`, IP IRQ + `on_irq_change` | `test_common` IRQ; `test_isp`/`test_ldc`/`test_sip` mask/latch/W1C/retention (prior DONE + later ERROR) | `docs/register-maps/*.md` | verified |
| §9 | ISP register map, conversions, errors, async job, stages, bounded memory | `include/ips/isp/*`, `src/ips/isp/*` | `test_isp`: golden pass-through/RGB→ARGB, invalid format/dim/stride/limits, DMA failures, IRQ retention, timed, reset-during-job | `docs/ip-specs/isp.md` | verified |
| §10 | LDC identity/radial, Q16.16, bilinear/clamp, bounded buffer, errors, async | `include/ips/ldc/*`, `src/ips/ldc/*` | `test_ldc`: golden identity/radial, k2 case, interpolation/coordinate units, limits, DMA failures, IRQ, timed, reset | `docs/ip-specs/ldc.md` | verified |
| §11 | SIP register map, commands, results, caps, async scheduler, engines, Key Vault, BootCtrl compat | `include/ips/sip/*`, `src/ips/sip/*`, `common/secure_buffer.h` | `test_secure` KATs; `test_sip`: SHA/HMAC/AES-CTR/AES-256/CMAC/ECDSA/LOAD_KEY, bad inputs, DMA failures, busy rejection, `hmac_boot` serialization, reset/zeroize, trace no-key-bytes, staged DMA timing (source mutation during read latency, reset in read/processing/write/completion phases, LOAD_KEY pending vault update), ECDSA valid/invalid processing-latency equality, zero-byte CMAC/ECDSA/LOAD_KEY latency (no zero-byte DMA fixed overhead) | `docs/register-maps/hsm.md`, `docs/ip-specs/sip.md` | verified |
| §11.6 / §12 | BootCtrl/OTP failure propagation, digest policy, reset domains | `bootctrl_module`, `RemoteOtp` | `test_secure`: OTP read failure → BAD_ARG, digest cleared after early failure; qtest `secure-boot*`, `reset-domains-secure` | `docs/register-maps/bootctrl.md` | verified |
| §12 | Layer separation (no Remote-Port in IPs), composition-only top | `cosim_top.cpp`, `include/ips/**`, `common/**`, `infrastructure/**`, `bridge_tlm.h` | grep check (`LAYER_CLEAN`); build; `test_common` | `docs/architecture/overview.md` | verified |
| §13 | Phase gates | per-phase deliverables | all 5 test binaries + full QEMU qtest suite (37/37) pass | `docs/verification/final-report.md` | verified |
| §14 | Deterministic tests, golden data, KATs, traceability | `tests/common`, `tests/isp`, `tests/ldc`, `tests/sip`, `tests/vectors` | all test binaries; golden vectors in `tests/vectors/` | this file | verified |
| §15 | Trace events, disabled by default, no key/payload leakage | `common/trace.h`, `src/common/trace.cpp` | `test_common` trace flags; `test_sip` captured-stderr no-key-bytes check | `docs/architecture/overview.md` | verified |
| §16 | Build system, deps, executable name/launch, no new warnings | `Makefile` | WSL build `build/autovsoc-cosim`; `make test`; QEMU `AUTOVSOC_SC_BIN` launch | `README.md`, `docs/verification/final-report.md` | verified |
| §18 | Acceptance criteria (§18.1–§18.5) and final report | all | full build + all tests + QEMU qtest suite + acceptance checklist | `docs/verification/final-report.md` | verified |

## Planned Hybrid SoC traceability (plan review 2026-12-31)

Plan-level acceptance/traceability is maintained in
`docs/implementation-plan/20-hybrid-soc-integration-contracts.md` §8. These rows are **planned**, not executed
evidence; implementation phases replace them with executed test names/results.

| Plan item | Requirement | Planned test / evidence | Authoritative plan |
|---|---|---|---|
| QWP boundary | Phase 0/1 make zero QEMU source edits; separate QWP-1..4 repos/code/qtests gate guest-visible features | Phase 0/1 tests assert manifest/contracts and explicit `UNSUPPORTED`; QWP qtest results + exact QEMU commit in run manifest | `20` §1.7, `08`, `09` |
| Canonical DMA pipeline | Single 9-stage order: master validate → firewall → IOVA 4 KiB split → SMMU translate → PA decode → PA region/target split → burst split → queue/WRR → target | `test_fabric`/`test_smmu` stage-order observers and fault/partial/region tests | `20` §4.2–4.3, `11`, `12` |
| Phase 5.5 guest execution | Real AArch64 guest firmware under QEMU TCG performs MMIO/DMA/IRQ/verify; host only boots/collects | Guest firmware result + host harness audit; non-identity SMMU translation and fault/no-side-effect tests | `21`, `19` |
| DMA payload ownership | `DmaRequest`/`DmaBurst` use refcounted `DmaPayloadHandle`; no raw pointer in queued objects | payload enqueue/release/split/cancel lifetime tests | `11` |
| Timing units | `T_fabric_transfer_ns = setup_latency_ns + ceil(burst_bytes * 1e9 / bytes_per_second)`; explicit units | timing unit test and no-double-count test | `11` |
| Address-map manifest | One JSON + `tools/socmap_gen.py` generates SystemC + QEMU headers; version/hash/QEMU compat + CI drift | `test_manifest_drift` / `make check-manifests` | `20` §6, `09` |
| MMU-L1 ABI | Concrete 64-bit descriptor bit fields, 40-bit 3-level walk, permissions/reserved bits, context/invalidation/walker policy; not ARM SMMUv3 | `test_smmu` descriptor/index/permission/reserved/walker-window/fault tests | `12` |
