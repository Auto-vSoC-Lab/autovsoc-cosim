# Phase 5 — Full co-simulation integration, documentation and traceability

Status: implemented (2026-12-31; full build, 5 test binaries, 37/37 QEMU qtests pass; docs updated)
Depends on: Phases 1–4 complete and green.

## Goal

Bind the refactored IPs into `AutoVSocCosimTop` cleanly, keep QEMU integration and invocation compatible, prove the
end-to-end QEMU guest scenarios, and publish final architecture/verification documents.

## Top-level composition (`src/cosim_top.cpp`)

- Construct `SocConfig::from_env()` (default `functional`, `timed` opt-in; trace env).
- Use `DeviceMap` entries for MMIO base/size (no scattered literals); register `RegTlmBridge` instances exactly as today:
  - HSM `0x2400_0000`, TRNG `0x2420_0000`, SecDebug `0x2430_0000`, BootCtrl `0x1000_8000`, ISP `0x2210_0000`, LDC `0x2220_0000`, size `0x1000`.
- Use `DmaMasterRegistry` names for memory views: `system` 0 (`sysmem` for HSM/BootCtrl), `isp` 2 (`isp_mem`), `ldc` 3 (`ldc_mem`).
- Instantiate IP modules (`IspModule`, `LdcModule`, `HsmModule`) plus unchanged `TrngModule`, `SecdebugModule`, `BootctrlModule`, `RemoteOtp`; pass timing params/profile and `TraceSink`.
- Bind `mm_*` sockets; bind `mm_ctrl` through `ResetController`; bind `sysmem.init_sock` to `mm_mem.sk`.
- IRQ wires: keep `wires` device 500 and 8 lines in same order; `update_irqs()` reads:
  - HSM `hsm.irq_done()/irq_err()/irq_alert()`,
  - TRNG `(trng.read_reg(0x08) & 1)`, SecDebug `state() >= 2`, BootCtrl `bootctrl.irq()`,
  - ISP `isp.irq()`, LDC `ldc.irq()`.
  - Each IP's `on_irq_change` callback is wired to `update_irqs()` in its own phase (ISP Phase 2, LDC Phase 3, SIP Phase 4) so delayed completion/error/W1C/reset updates wires event-driven; Phase 5 verifies wiring/documentation only.
  - Default functional-profile qtest checks validate immediate completion visibility; a delayed Timed-profile QEMU scenario requires a coordinated QEMU qtest change (env `AUTOVSOC_PROFILE=timed` + polling loop) and is a follow-up, not a cosim-only gate — timed behavior is covered by standalone SystemC tests in Phases 2–4.
- `ResetController::reset_module(id)` maps ids 1..6 to `reset()` of corresponding IP/module and then calls `update_irqs()`; stale completions prevented by IP generation counters.
- `cosim_top.cpp` contains no algorithms/register logic; only composition/binding/control callbacks.

## Adapter organisation

- Move/keep Remote-Port-specific code per spec §12.4: `src/qemu_bridge/` (`reg_tlm_bridge.h`, `ctrl_bridge.h`, `remote_memory.h/.cpp`, `remote_otp.h`) or keep `src/bridge_tlm.h` as the adapter header; IP headers include only `common/`, `infrastructure/`, `ips/` headers (no Remote-Port includes). Verify with grep in tests/CI step.
- Preserve `RemoteMemory`/`MasterSecureMemory` `genattr_extension` master-id behaviour; no new transport attributes.

## QEMU end-to-end verification (WSL)

- Build:
  ```bash
  make -C /mnt/d/Auto-vSoC-Lab/autovsoc-cosim BUILD=/home/duoq/autovsoc-cosim-repo-build -j4
  make -C /mnt/d/Auto-vSoC-Lab/autovsoc-cosim BUILD=/home/duoq/autovsoc-cosim-repo-build test
  ```
- Run qtest with fresh binary:
  ```bash
  export QTEST_QEMU_BINARY=/home/duoq/autovsoc-build/qemu-system-aarch64
  export AUTOVSOC_SC_BIN=/home/duoq/autovsoc-cosim-repo-build/autovsoc-cosim
  /home/duoq/autovsoc-build/tests/qtest/autovsoc-v1-test \
      -p /aarch64/autovsoc-v1/secure-systemc-smoke \
      -p /aarch64/autovsoc-v1/secure-systemc-full \
      -p /aarch64/autovsoc-v1/secure-systemc-boot-negative \
      -p /aarch64/autovsoc-v1/video-systemc \
      -p /aarch64/autovsoc-v1/video-systemc-pipeline \
      -p /aarch64/autovsoc-v1/all-systemc
  ```
- Required end-to-end scenarios (spec §13 Phase 5):
  1. QEMU guest writes ISP registers, starts conversion, observes IRQ/polls, checks output bytes in guest memory (`video-systemc`, `isp`).
  2. QEMU guest writes LDC registers, starts correction, checks output (`video-systemc`, `ldc`).
  3. QEMU guest writes SIP registers, starts SHA-256, checks digest in guest memory (`secure-systemc-full`).
  4. QEMU guest starts AES-CTR, checks output buffer (`secure-systemc-full`).
  5. Reset an IP (QEMU reset domain / `RP_DEV_CTRL`) and verify no stale IRQ or completion (`reset-domains-secure`, reset scenario).
  6. Verify ISP/LDC DMA master routing still uses QEMU DMA-fabric master ids 2/3 (`platform-smmu`, `dma-fabric`, `video-systemc-pipeline`).
- Also run the remaining qtests not consuming SystemC (`hsm`, `isp`, `ldc`, `secure-boot`, etc.) or full `autovsoc-v1-test` to confirm no regression; record pass/fail/skip.
- BootCtrl/RemoteOtp hardening is implemented in source (2026-12-31: OTP transport failures → `BAD_ARG (5)`, digest cleared at START); Phase 5 verifies secure-boot/reset-domain qtests pass and records the evidence.

## Documentation deliverables

- Proposed documentation structure (from Opus review): `docs/README.md` (source-of-truth index and precedence), `docs/architecture/{current-state,overview,terminology,timing-and-reset,transport-and-dma,limitations}.md`, `docs/ip-specs/{template,isp,ldc,sip,trng,secdebug,bootctrl}.md`, `docs/register-maps/*.md` (normative ABI), `docs/verification/{baseline-report,requirements-to-tests,final-report}.md`, optional `docs/legacy/` archive only when real superseded docs exist.
- `docs/architecture/overview.md`: final architecture diagram (logical layers), component mapping current → target, layer boundaries.
- `docs/architecture/terminology.md`: definitions (Functional vs Timed profile, hardware IP, model resource limit, simulation estimate/TBD, master_id routing key vs StreamID, job context/generation, on_irq_change/callback).
- `docs/architecture/timing-and-reset.md`: normative completion/IRQ/reset contract, profile configuration (`AUTOVSOC_PROFILE=functional|timed`), timing formulas, delay ownership policy, parameters (all simulation estimates/TBD), example simulation-time result from a timed test, IRQ publication order and latch retention rule, reset cancellation rule.
- `docs/architecture/limitations.md`: known limitations/TBDs — no cycle accuracy/RTL, legacy Remote-Port v4.x bounds (no byte enables/ATS/extended attrs), software Key Vault, OpenSSL backend caveats, TRNG deterministic mode non-production, OTP owned by QEMU, SMMU/fabric POC boundaries, LDC whole-frame buffer footprint and configurable max, no new silicon registers/rates invented.
- `docs/verification/requirements-to-tests.md`: complete traceability matrix (spec section → source files → test(s) → doc), covering every externally visible feature.
- `docs/verification/final-report.md`: all 10 items required by spec §18.5:
  1. final architecture diagram;
  2. current-to-target component mapping;
  3. added/modified/deleted files;
  4. register compatibility report (IDs/windows/IRQ/registers/commands/results/caps);
  5. Remote-Port/DMA routing explanation (master 0/2/3, legacy transport);
  6. build commands and actual output summary;
  7. tests executed and pass/fail results (unit + IP + qtest);
  8. timing model configuration and example simulation-time result;
  9. known limitations/TBDs;
  10. recommended next milestone.
- Update `README.md`: repository layout, build/test targets (`test_common`, `test_isp`, `test_ldc`, `test_sip`, `test_secure`), profile/trace environment variables, QEMU integration commands.

## Acceptance checklist (spec §18)

Verify and record each item as pass/fail with evidence:
- §18.1 architecture: ISP/LDC/SIP separate subsystems; no Remote-Port deps in IPs; reusable helpers; stages/engines; `cosim_top.cpp` composition only; adapter boundary.
- §18.2 hardware behaviour: async in timed profile; BUSY observable; deterministic done/error; DMA error propagation; IRQ after publication; reset cancels active work/stale IRQ; configured timing affects `sc_time`.
- §18.3 compatibility: device IDs, windows, register offsets, command/result/cap bits, IRQ wire indices, launch/test harness, ISP/LDC master IDs 2/3, BootCtrl HSM API.
- §18.4 quality: TLM payload validation tests; overflow-safe DMA math; bounded guest allocations; key zeroization/not logged; warnings clean (`-Wall -Wextra`); deterministic tests; docs match implementation.
- Mention IRQ latch retention, model resource limits declared as simulation constraints, explicit little-endian register access, and BootCtrl/OTP failure propagation test evidence in the final report.

## Build / Makefile final state

- Sources list includes `src/common/**`, `src/infrastructure/**`, `src/ips/**`, adapter sources, existing secure modules.
- Targets: `all` → `build/autovsoc-cosim`; `test` runs `test_common`, `test_isp`, `test_ldc`, `test_sip`, `test_secure`; keep `deps`, `clean`.
- No hard-coded local paths in repo; `BUILD`/`CXXFLAGS`/`LDLIBS` overrides remain.

## Gate

Full build without new warnings; all unit/IP tests pass; all listed QEMU integration tests pass with fresh binary; docs and traceability complete; acceptance checklist fully checked.
