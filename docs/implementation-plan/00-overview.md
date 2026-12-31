# Auto-vSoC cosim IP-platform refactor — implementation plan

Status: implemented (2026-12-31, Phases 1–5 complete; all standalone tests and 37/37 QEMU autovsoc-v1 qtests pass)
Inputs: `promts/DeepSeek_Implementation_Prompt_Auto-vSoC.txt`, `promts/Auto-vSoC_Hardware-IP_SystemC_Architecture_Spec_v0.1.md` (verified/amended 2026-12-31)
Target repo: `D:\Auto-vSoC-Lab\autovsoc-cosim` (clean at `6c9adb3`)

## 1. Goal

Turn the existing functional co-sim backend (2178 lines: inline ISP/LDC, synchronous HSM, monolithic `bridge_tlm.h`) into an
IP-centric SystemC TLM platform with three first-class hardware subsystems — **ISP**, **LDC**, **SIP** — that:

- own MMIO register banks, job state machines, DMA initiators, IRQ/status logic, reset sequencing, bounded internal stages and configurable approximate timing;
- stay QEMU-ABI compatible (device IDs, MMIO windows, IRQ wires, register maps, commands, result codes, DMA `master_id` routing);
- keep the default launch `./build/autovsoc-cosim <unix-socket>` and the existing QEMU qtest flow passing unchanged.

## 2. Non-negotiables (from spec + verified repo/QEMU state)

- **ABI freeze**: RP device IDs 1..6, 20, 90, 500; MMIO bases/sizes (§1.1); IRQ wires 0..7; ISP offsets `0x00..0x34`; LDC offsets `0x00..0x40`; HSM offsets `0x00..0x38`, commands 1..7, result codes 0..6, capability bits; DMA `master_id` 0 (generic), 2 (ISP), 3 (LDC).
- **Default profile = functional (normative)**: QEMU qtest writes an IP command and immediately reads status/result/IRQ in the next MMIO transaction. **In functional profile the command/START MMIO write must not return to the QEMU peer until DONE/ERROR, result/status, successful output memory writes, and IRQ state are visible to the next MMIO transaction** — no polling, no extra `sc_start()`, no reliance on an unspecified delta-cycle notification. Implement via a common job-executor fast path or a proven adapter-level delta-drain mechanism. Timed profile is opt-in, returns with BUSY observable, and must not change the launch form.
- **IRQ latch retention**: START/COMMAND clears operation status/busy state as currently defined but MUST NOT clear latched IRQ status. W1C and reset are the only clear mechanisms; a later error may coexist with an uncleared prior DONE bit. BootCtrl is the exception (its `run()` clears its own IRQ status at start).
- **Layer isolation**: IP sources include no Remote-Port headers; Remote-Port protocol code lives only in the adapter/top layer; `cosim_top.cpp` is composition/binding only.
- **No invented hardware**: no new registers/commands/modes, no silicon clock rates, no AXI/SMMU/ATS claims; unknown timing values are `TBD` and configurable.
- **Safety**: overflow-safe 64-bit range checks before allocation; guest-controlled dimensions/lengths bounded before allocation; DMA chunking default 4096 bytes (matches current `RemoteMemory`); no partial transfer reported as success.
- **Security**: Key Vault zeroization via OpenSSL cleanse; no key bytes in logs/traces; HMAC/ECDSA semantics unchanged.
- **Build**: C++17, SystemC 2.3.4, libsystemctlm-soc/Remote-Port, OpenSSL; no new dependencies; `make` → `build/autovsoc-cosim`; `make test`; warnings clean.

## 3. Baseline snapshot (verified)

- cosim repo baseline at `6c9adb3`; 20 headers/sources/tests, 2178 lines total. Working tree now carries untracked `docs/`, `tests/vectors/` and the 2026-12-31 safety hardening edits (uncommitted).
- **Post-Phase-0 safety hardening applied 2026-12-31** (still synchronous/inline, no Phase 1+ architecture):
  `RegTlmBridge`/`CtrlBridge`/`RemoteMemory` validation; Key Vault `OPENSSL_cleanse` + RAII temp-buffer cleanse;
  AES-CTR 64-bit source/IV/dest range validation; AES-CMAC zero-length skip-read; `OtpTarget`/`RemoteOtp`
  success/failure propagation mapped to `BAD_ARG`, BootCtrl digest cleared at START. `make` + `make test` pass
  (bridge checks and hardening cases added to `tests/test_secure.cpp`). This reduces Phase 1/4 work but does not
  change the phase structure; QEMU qtests still pending.
- Existing pieces to reuse: `ShaEngine`/`AesEngine`/`EcdsaEngine`/`CryptoEngine` (OpenSSL backends), `KeyVault` (16 slots, max 64 B), `HsmModule::hmac_boot` used by `BootctrlModule`, ISP/LDC pixel code in headers, `TrngModule`, `SecdebugModule`, `RemoteOtp`, `SimpleMemory` test double.
- QEMU (WSL `/home/duoq/autovsoc-src` @ `2187f4bf45`, `== origin/master`): windows are generic `autovsoc-rport-proxy`; register/command contract exercised by `tests/qtest/autovsoc-v1-test.c`; qtest spawns cosim via `AUTOVSOC_SC_BIN` (fallback `/home/duoq/autovsoc-cosim-build/autovsoc-cosim`, refreshed to current build).
- Build/test environment: WSL Ubuntu, system SystemC 2.3.4, `make -C /mnt/d/Auto-vSoC-Lab/autovsoc-cosim BUILD=/home/duoq/autovsoc-cosim-repo-build -j4`; QEMU build `/home/duoq/autovsoc-build`; qtest needs `QTEST_QEMU_BINARY=/home/duoq/autovsoc-build/qemu-system-aarch64`.

## 4. Target layers and composition

| Layer | Contents | Files (target) |
|---|---|---|
| Adapter | hardened `RegTlmBridge`, `CtrlBridge`, `RemoteMemory`/`MasterSecureMemory`, `RemoteOtp`, rport registration/wires | `src/qemu_bridge/*` (or keep `src/bridge_tlm.h` as thin adapter) |
| SoC infrastructure | `SocConfig` + timing profile, clock domains, reset distribution, device map, DMA master registry, trace sink | `include/infrastructure/*`, `src/infrastructure/*` |
| Common IP helpers | `IpJobState`, generation counter, `IrqController`, `RegisterAccess` policies, `DmaChannel`, timing formula helpers | `include/common/*`, `src/common/*` |
| Hardware IPs | ISP (register bank, job controller, input/pipeline/output stages, DMA, timing, IRQ); LDC (register bank, job controller, coordinate generator, sampler/bilinear, DMA, timing, IRQ); SIP (register bank, command scheduler, SHA/AES/HMAC/ECDSA engines, KeyVault, DMA, timing, IRQ) | `include/ips/**`, `src/ips/**` |
| Top | instantiate, bind sockets/clocks/reset/IRQ wires, reset callbacks | `src/cosim_top.cpp` |
| Tests | common, per-IP, integration; keep/extend `tests/test_secure.cpp` | `tests/**` |
| Docs | current-state, register maps, architecture, verification matrix | `docs/**` |

- TRNG, SecDebug, BootCtrl stay separate devices (ABI unchanged). `BootctrlModule` keeps a `HsmModule*` handle; `HsmModule` remains the canonical QEMU-facing class (internally refactored into SIP components) so BootCtrl needs no functional change.
- Engines (`ShaEngine`, `AesEngine`, `EcdsaEngine`, `CryptoEngine`) remain computing backends; scheduling/DMA/IRQ/status ownership moves to SIP.

## 5. Key design decisions

- **D1 Job execution**: each IP has a job controller + worker with command event and monotonic generation counter. Command write latches immutable job context and enters BUSY. **Functional profile (normative):** the command write must return only after DONE/ERROR, result/status, successful output memory writes, and IRQ state are visible to the next MMIO transaction; implement via a common job-executor fast path or proven adapter delta-drain, and verify with an immediate read-after-write QEMU test in Phase 2. **Timed profile:** command write returns with BUSY observable; worker completion is event-driven and delayed by modeled `sc_time` per stage/DMA formula. IRQ outputs update through an `on_irq_change` callback bound to top `update_irqs()` in each IP phase (before that phase's QEMU gate). Reset bumps generation and cancels stale completion; START/COMMAND clears operation status/busy but never latched IRQ status (W1C/reset only).
- **D2 Timing**: single `SocConfig` with `TimingProfile {Functional, Timed}` selected by env var (default `functional`; e.g. `AUTOVSOC_PROFILE=timed`) plus per-IP TBD/estimated parameters; formulas from spec §7.3; deterministic `sc_time`.
- **D3 DMA**: one `DmaChannel` around a TLM initiator socket implementing chunked read/write, checked ranges (reject > 2^32, overflow, null), response checking, byte accounting, optional delay; master views stay `RemoteMemory` master 0/2/3.
- **D4 IRQ**: per-IP `IrqController` with latched status, enable mask, W1C clear, level output `(status & enable) != 0`; top wires update when IP IRQ changes (not only on MMIO access).
- **D5 Register access**: keep existing offsets/encodings; add descriptor tables per IP with reset value/access policy/side effects/bit masks; RO/WO/RW/W1C/reserved policy per spec §5.4.
- **D6 Bridge hardening (mostly applied 2026-12-31)**: `RegTlmBridge` validates null reg, `data_ptr`, `data_length==4`, streaming width, rejects byte enables, exact read/write command, alignment, checked range, reserved offsets; returns appropriate TLM error status. `RemoteMemory::xfer` adds 64-bit range/null/zero-length validation while keeping 4096 chunk. Already in `src/bridge_tlm.h`: payload/command/byte-enable/streaming-width/range checks, `RemoteMemory` zero-length/null/range, `CtrlBridge` metadata checks. Remaining Phase 1: explicit little-endian load/store (D12), configurable register-access delay, `DmaChannel` wrapper, `test_common` suite.
- **D7 Tests**: new standalone test binaries (no QEMU) using `SimpleMemory` for IP/system SC tests; existing secure KAT test migrated/extended; QEMU qtests gate Phase 5.
- **D8 Tracing**: lightweight `TraceSink` (disabled by default, enabled by env e.g. `AUTOVSOC_TRACE`), emits listed event types with sim timestamp, IP, job/generation, op, addr/len, result; never key bytes/plaintext.
- **D9 Capability/backend policy (SIP)**: OpenSSL EC backend is mandatory in this build; `CryptoEngine::ecdsa_supported()` returns `true` and capability bit 5 is unconditionally advertised. Document that policy; do not describe conditional ECDSA detection unless real backend detection and a capability-off test are implemented.
- **D10 Resource limits**: ISP stride, LDC frame size, and any new bounds are configurable simulation-model resource limits, not existing hardware ABI guarantees. Document defaults, external error mapping (existing error bits/result codes), and compatibility impact; all QEMU qtest configurations must remain accepted.
- **D11 BootCtrl/OTP hardening (implemented 2026-12-31)**: `OtpTarget::read_word`/`or_bits` return `bool`; `RemoteOtp` propagates failures; BootCtrl maps OTP read/burn failure to existing `BAD_ARG (5)` (no new ABI bits) and clears `digest_` at START. Tests added in `tests/test_secure.cpp`; still verify BootCtrl reset-domain and secure-boot QEMU qtests in Phase 4/5.
- **D12 Explicit little-endian**: `RegTlmBridge` must use explicit little-endian load/store (or explicitly test and document a little-endian host assumption); ABI register values are little-endian.

## 6. Phases and gates

| Phase | Deliverable | Gate |
|---|---|---|
| 0 | `docs/architecture/current-state.md`, `docs/register-maps/*.md`, baseline build/test report, golden ISP/LDC captures | baseline known, build + `make test` run |
| 1 | common infra + bridge hardening completion (explicit LE, access delay, `DmaChannel`) + tests | infra tests pass; existing build/test valid |
| 2 | ISP subsystem (async job, stages, DMA, IRQ, reset, timing) + tests | ISP tests + QEMU ISP path pass |
| 3 | LDC subsystem (mode 0/1, Q16.16, bounded buffer, DMA, IRQ) + tests | LDC tests + QEMU LDC path pass |
| 4 | SIP subsystem (async scheduler, engines, KeyVault hardening preserved from baseline, BootCtrl compat) + tests | secure tests + BootCtrl pass |
| 5 | top-level binding, QEMU end-to-end scenarios, docs + traceability | full build/unit/IP/integration tests pass |

## 7. Risks and mitigations

- **Async vs qtest read-after-write**: mitigate with the normative functional fast-path/delta-drain rule (D1) and an immediate read-after-write QEMU test at the end of Phase 2; do not proceed until it passes.
- **IRQ wire refresh**: current `update_irqs()` runs on MMIO access and reset; bind each IP's `on_irq_change` callback in that IP's phase (Phases 2–4) before its QEMU gate so timed completion/error/reset asserts/deasserts wires event-driven.
- **IRQ latch ambiguity**: START/COMMAND must not clear latched IRQ_STATUS (Opus review #3); tests must cover prior DONE + later ERROR coexistence.
- **BootCtrl/OTP failure**: source hardening applied 2026-12-31 (D11: OTP failures → `BAD_ARG`, digest cleared at START, tests in `test_secure`); QEMU secure-boot/reset-domain qtests still to run in Phase 4/5.
- **Limit rejection compatibility**: new stride/frame-size limits are simulation-model constraints (D10); check all existing qtest configurations remain valid.
- **Hidden ABI coupling**: BootCtrl uses `HsmModule::hmac_boot`; keep signature and synchronous helper behavior for boot flow while MMIO commands become async.
- **Bounded memory**: LDC loads whole source frame (max 256×256×4 ≈ 256 KiB); document limits, add configurable max, validate before allocation.
- **WSL path/CRLF**: build only in WSL ext4 build dir; never build from CRLF checkout directly.
- **Uncommitted changes**: working tree has docs/vectors plus 2026-12-31 safety hardening; commit them before creating the Phase 1 implementation branch.

## 8. Open TBDs (to resolve during implementation)

- Exact timing parameter names/defaults (all simulation estimates, documented as TBD).
- Env var names for profile/trace (proposal: `AUTOVSOC_PROFILE`, `AUTOVSOC_TRACE`).
- Whether legacy header filenames (`include/hsm_module.h`, `isp_module.h`, `ldc_module.h`) stay as compatibility wrappers forwarding to `ips/**`.
- Whether QEMU qtest fallback path is patched upstream (out of scope for cosim repo).

## 9. Plan files

- `00-overview.md` (this file)
- `01-phase0-baseline.md` — Phase 0 baseline capture and docs
- `02-phase1-common-infrastructure.md` — Phase 1 common infrastructure + tests
- `03-phase2-isp.md` — Phase 2 ISP subsystem + tests
- `04-phase3-ldc.md` — Phase 3 LDC subsystem + tests
- `05-phase4-sip.md` — Phase 4 SIP subsystem + tests
- `06-phase5-integration.md` — Phase 5 integration, QEMU tests, docs, traceability

## 10. Successor milestone — Auto-vSoC Hybrid SoC (spec v1.0)

Input: `promts/autovsoc_hybrid_soc_hw_spec_v1.0.md` (R-Car-X5H-inspired hybrid virtual SoC, QEMU CPU +
SystemC/TLM modeled SoC hardware).

Current state at handoff (2026-12-31):

- cosim branch `feature/ip-centric-ip-subsystems` @ `45704fc` (this milestone complete); QEMU source
  `/home/duoq/autovsoc-src` @ `2187f4bf45`; QEMU built binary is stale/dirty (`v11.2.0-368-gb39a05ad79-dirty`)
  and must be rebuilt from HEAD before Phase 0 sign-off.
- Feasibility audit completed (`07-hybrid-soc-overview.md`): QEMU `autovsoc-v1` already instantiates
  2× cortex-a720ae + 2× cortex-r52 + 2× cortex-m85; CPU RAM/fetch accesses bypass SystemC (no interception);
  chosen Phase 0/1 memory mode is **`qemu_direct`**; `architectural_fabric` gated.
- Spec §7 proposed address map conflicts with actual QEMU map (UART/PL080/CAN/GIC/SMMU/DPU/GPEX ECAM); Phase 1
  must derive `SocAddressMap` from actual QEMU constants + legacy `DeviceMap`.
- Only **Phase 0 (docs/rebuilt-QEMU evidence)** and **Phase 1 (platform skeleton)** are authorized now; Phase 2+
  require review after Phase 1.
- New plan files: `07-hybrid-soc-overview.md`, `08-hybrid-soc-phase0-feasibility.md`,
  `09-hybrid-soc-phase1-platform.md`, `10-hybrid-soc-phase2-memory-service.md`,
  `11-hybrid-soc-phase3-dma-fabric.md`, `12-hybrid-soc-phase4-smmu-firewall.md`,
  `13-hybrid-soc-phase5-dram-controller.md`, `14-hybrid-soc-phase6-core-ip-camera.md`,
  `15-hybrid-soc-phase7-system-control-mhu-irq.md`, `16-hybrid-soc-phase8-npu-display.md`,
  `17-hybrid-soc-phase9-sail-scp.md`, `18-hybrid-soc-phase10-hsio-peripherals.md`,
  `19-hybrid-soc-phase11-verification.md`.
