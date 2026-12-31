# Hybrid SoC Phase 0 — Feasibility and architecture freeze

Status: audit complete (2026-12-31); in-repo documentation deliverables and rebuilt-QEMU evidence pending
Depends on: `07-hybrid-soc-overview.md` audit; no source code changes in this phase
Controlling spec: `promts/autovsoc_hybrid_soc_hw_spec_v1.0.md` §16 Phase 0 / §22

## Goal

Close the risks that could invalidate the hybrid QEMU+SystemC design before any Phase 1 source edits:
prove the actual QEMU CPU backends and memory paths, freeze the ownership/bridge contract, and document
CPU/memory limitations honestly.

## Baseline facts already established by the audit

- cosim branch `feature/ip-centric-ip-subsystems` @ `45704fca9535826d14c42fcc9ae25e5304a937b2`, clean,
  identical to `origin`.
- QEMU source `/home/duoq/autovsoc-src` @ `2187f4bf45...` (`v11.2.0-369-g2187f4bf45`, branch
  `feature/autovsoc-v1`, clean).
- QEMU build binary reports `v11.2.0-368-gb39a05ad79-dirty` (built 16:51, source HEAD commit 16:58) — stale/dirty
  provenance; rebuild required.
- `autovsoc-v1` machine has 2× `cortex-a720ae`, 2× `cortex-r52`, 2× `cortex-m85` (1 SCP + 1 Security) in one
  QEMU process; `machine-init` and `cpu-probe` qtests pass on the existing build.
- CPU instruction fetch/data accesses go directly to QEMU MemoryRegions (`machine->ram` at `0x8000_0000`);
  no CPU RAM/fetch interception into SystemC exists. Remote-Port is MMIO proxies + SystemC-initiated memory only.
- Spec §7 proposed address map overlaps current QEMU devices (sysctrl/UART/PL080/CAN/GIC/SMMU/DPU/GPEX/SRAM);
  current QEMU/legacy map must win unless an explicit migration is approved.

## Tasks

1. **QEMU provenance / rebuild**
   - Rebuild QEMU from `/home/duoq/autovsoc-src` HEAD `2187f4bf45` into `/home/duoq/autovsoc-build`
     (existing Meson/Ninja build); capture command, exit code, `qemu-system-aarch64 --version` and binary timestamp.
   - Verify `--version` reports source HEAD (`g2187f4bf45`), not `gb39a05ad79-dirty`; record SystemC/GCC versions
     (`2.3.4-Accellera`, GCC 13.3.0).
   - Rerun `autovsoc-v1-test -p .../machine-init -p .../cpu-probe` and the 6 SystemC qtests + full 37 qtest suite
     with the freshly built QEMU and fresh `AUTOVSOC_SC_BIN`.
2. **CPU feasibility evidence**
   - Record `-cpu help` available models relevant to domains (`cortex-a720ae`, `cortex-r52`, `cortex-m85`,
     plus A72/R5/R5F/N2 as reference only).
   - Record QOM CPU types, MPIDR/affinity, CPU views and result of `machine-init`/`cpu-probe`; document
     source-verified caveats:
     - A720AE TCG model, hardcoded ID regs, `SCTLR_EL3` copied from A710, PMUv3p5 vs PMUv3p7, SVE 128-bit;
     - R52 TCG model in fork (not R5 substitute); no DCLS hardware;
     - M85 PACBTI unsupported (no-PACBTI reported), caches not implemented, flat 1 MiB SRAM vs 64+64 KiB TCM target.
3. **Memory-path evidence / decision**
   - Document all paths: CPU fetch/load/store (QEMU direct RAM/MemoryRegion), CPU MMIO to six SystemC proxies,
     CPU MMIO to QEMU-native devices, SystemC DMA master 0/2/3 via Remote-Port dev 20, QEMU-side DMA fabric/SMMU
     routing, IRQ wires, reset/control.
   - Confirm no QEMU CPU memory-interception hook exists; record why `cpu_data_bridge`/`all_access_bridge` require a
     future QEMU/TLM memory-backend prototype (TCG RAM pointers, DMI, TB invalidation, atomics/exclusives, ordering).
   - Freeze decision **D0**: Phase 0/1 memory mode = `qemu_direct`; CPU RAM traffic is explicitly bypassed and
     documented. `architectural_fabric` is gated, not claimed.
4. **Ownership / address-map freeze**
   - Produce current-vs-target ownership matrix for every subsystem group in spec Appendix A.
   - Record exact legacy DeviceMap/QEMU bases; record §7 conflicts; Phase 1 will derive `SocAddressMap` from actual
     QEMU constants + legacy `DeviceMap`, not from the proposed table verbatim.
   - Record namespace separation: `logical_master_id` vs `stream_id` vs `qemu_remote_port_master_id`.
5. **Documentation deliverables (in `autovsoc-cosim/docs/`)**
   - Add `docs/architecture/cpu-backend-matrix.md` — CPU models, IDs/features, probe evidence, limitations,
     capability-manifest fields, QEMU revision/build provenance.
   - Add `docs/architecture/qemu-systemc-boundary.md` — ownership, all memory/bridge paths, `qemu_direct` decision,
     CPU bypass statement, existing-proxy ABI, and the Phase 0/Phase 1 vs QWP-1..4 boundary (contract §1.7).
   - Add `docs/architecture/ownership-matrix.md` — full current-vs-target ownership table (spec Appendix A mapping).
   - Add `docs/verification/phase0-feasibility-report.md` — commands, exit codes, test counts, exact QEMU binary
     version/commit, release-manifest fields (Appendix C template).
   - Update `docs/README.md`, `docs/architecture/overview.md`, `docs/architecture/limitations.md`,
     `docs/verification/requirements-to-tests.md` only where needed to reference the new Phase 0 docs.
6. **No QEMU source changes in Phase 0**
   - Use existing qtests as MMIO/IRQ/DMA smoke evidence (`secure-systemc-smoke`, `secure-systemc-full`,
     `video-systemc`, `video-systemc-pipeline`, `all-systemc`, `machine-init`, `cpu-probe`).
   - If a new QEMU-side smoke test is later required, track it as a separate QEMU-fork change with its own commit;
     do not edit QEMU as part of this cosim phase.

## Review corrections (plan review 2026-12-31) — required before sign-off

1. **QEMU ↔ SystemC integration contract feasibility — documentation only in Phase 0**
   (`20-hybrid-soc-integration-contracts.md` §1, §1.7): read-only analysis and written contract for
   manifest-driven generic proxy/device registration, device-ID allocation (reserved 1–6/20/90/500; new group
   IDs 100–199 etc.), MMIO aperture manifest, IRQ aggregator/new wires device, and SystemC→QEMU CPU
   reset/release/power-control endpoint. Phase 0 records the separate **QEMU Integration Work Package (QWP)**
   boundary, repository, dependencies, expected QEMU code changes and required qtests (QWP-1..4 in contract
   §1.7); it does **not** edit QEMU source or implement endpoints. New SystemC IPs remain not guest-accessible
   until the relevant QWP patch + qtest passes.
2. **Simulation time synchronization prototype — measurable acceptance criteria** (contract §5): measure
   QEMU `QEMU_CLOCK_VIRTUAL` vs SystemC `sc_time` using the existing bridge/`RP_CMD_SYNC` and cosim-side
   logging/harness only (no QEMU source edits); verify `RP_CMD_SYNC`/loosely-timed synchronizer behavior
   (`hw/misc/autovsoc-rport.c`, `remote-port-tlm.cc`). Deliverable
   `docs/architecture/qemu-systemc-time-sync.md` must record evidence for all criteria:

   | Property | Required evidence |
   |---|---|
   | Causality | An event that happens before another is never observed after its dependent event; log transaction ordering across MMIO/IRQ/DMA. |
   | Monotonicity | Each domain's timestamps never go backwards; global timestamp monotonic. |
   | Deadlock | No hang when QEMU waits on SystemC and SystemC waits on QEMU; stress blocking MMIO/DMA/IRQ and idle gaps. |
   | IRQ ordering | IP status/result is visible before the CPU observes the IRQ; handler clear/W1C ordering verified. |
   | Timed job progress | After MMIO START returns `BUSY`, the SystemC `SC_THREAD` worker keeps progressing (`wait(sc_time)` → DMA/completion → IRQ) **while QEMU TCG continues executing guest instructions/polling**. Explicitly test the sequence: QEMU MMIO START → SystemC `b_transport()` returns BUSY → QEMU resumes/polls → SystemC SC_THREAD wakes/completes DMA → IRQ delivered to QEMU CPU. If the execution model cannot provide this concurrency, record the limitation and treat async timed jobs as blocked/fail Phase 0 gate. |
   | Repeatability | Same input and schedule produce identical functional results and deterministic ordering (timestamps may be measured but functional outcome/digest identical). |

   This async-worker progress check is a foundation for asynchronous DMA/timed behavior, not merely timestamp
   comparison. Do not claim synchronized CPU/SystemC global time before evidence; any QEMU-side instrumentation
   would be a separate QWP, not a Phase 0 source edit.
3. **Versioned address-map manifest + QEMU consistency check** (contract §6): `configs/soc_address_map.json`
   is the single manifest; `tools/socmap_gen.py` generates both the SystemC header and QEMU fork header
   `autovsoc-v1-map.h` (QEMU header committed by QWP-1); CI drift test regenerates/diffs both and checks QEMU
   `autovsoc-v1.h` baseline constants and legacy `DeviceMap`; reconcile DRAM capacity (QEMU default 1 GiB vs
   spec 512 MiB) via explicit `-m`/manifest agreement. Phase 0 freezes the manifest schema/version and
   baseline bytes; generated-header implementation is Phase 1 (SystemC side) + QWP-1 (QEMU side).
4. **Memory ownership/accessibility matrix** (contract §3): document storage owner, CPU path, SystemC DMA path,
   backend, security/reset policy and mapping owner for DRAM, Boot ROM, APP/Safety/SCP/SEC SRAMs, new SystemC
   SRAMs, TCM, hardware-local/DMA-only/test-only memory; avoid duplicate boot image/DRAM backing.
5. **DMA/SMMU routing and double-translation gate** (contract §4, §1.7): record legacy vs migrated/new paths,
   one authoritative fabric/SMMU per path, canonical 9-stage DMA pipeline and page-table walker direct path;
   record decision **D3** and its required **QWP-4** (validate `master_id=0` direct route by source proof/qtest
   or implement new manifest route with qtest). Phase 0 only records feasibility/decision and QWP requirement;
   Phase 3 migration requires QWP-4 pass before committing to QEMU RAM.
6. **Deliverables additions:** updated ownership/memory/DMA diagrams in `docs/architecture/` and updated
   Phase 1/2/3/4 references (`20-hybrid-soc-integration-contracts.md` §1.7, §4.3, §6, §7, §8).
7. **Phase 5.5 gate:** plan and schedule the bootable vertical slice immediately after Phase 5
   (`21-hybrid-soc-phase5.5-bootable-slice.md`); guest firmware (not host qtest MMIO) must perform the driver
   sequence; no Phase 6+ implementation starts before it passes.

## Acceptance gate

- Rebuilt QEMU binary version matches source HEAD `2187f4bf45`; commands/output captured in the feasibility report.
- `machine-init`, `cpu-probe`, all six SystemC qtests and full 37/37 qtests pass on the rebuilt QEMU + fresh
  `build/autovsoc-cosim`.
- CPU capability matrix records exact supported/unsupported features (no A720AE/R52/M85 vendor-fidelity claim, no
  cycle accuracy, no coherency claim).
- Boundary doc explicitly states CPU RAM traffic bypasses SystemC in `qemu_direct`; no architectural-fabric claim.
- Ownership matrix and address-map conflict table recorded; legacy ABI/DeviceMap unchanged.
- No cosim source edits in Phase 0; docs committed separately from Phase 1 code. **Zero QEMU source edits** in
  Phase 0/1: contract §1.7 QWP (separate QEMU repository, code changes, qtests, gates) is documented and
  deferred to its own work package; guest-visible features remain gated on the corresponding QWP pass.
- Time-sync prototype uses existing QEMU/bridge and cosim harness only; `qemu-systemc-time-sync.md` records
  evidence for causality, monotonicity, deadlock freedom, IRQ status-before-IRQ ordering, timed-job progress
  while QEMU guest continues (including the MMIO START→BUSY→SC_THREAD→DMA→IRQ sequence), and repeatability; no
  global-time/coherency claim beyond evidence. Address-map manifest method and versioned schema/baseline are
  frozen (`configs/soc_address_map.json` → `tools/socmap_gen.py` headers).

## Risks / TBDs to carry forward

- QEMU source/binary mismatch (must resolve via rebuild).
- Address-map conflicts between spec §7 and actual QEMU machine.
- Vendor-specific TRM data (A720AE/R52/M85 exact features, R-Car X5H map/frequencies) remains `TBD-TRM`.
- CPU memory interception requires future QEMU/TLM prototype; `architectural_fabric` entry gate not met.
- M85 TCM layout (64+64 KiB vs current flat 1 MiB SRAM) and security SRAM ownership TBD.
- QEMU-native device migration to SystemC (CSI/DPU/OTP/GIC/PL080/etc.) creates duplicate-owner risk; Phase 1 only
  adds registries/config, no migration.
