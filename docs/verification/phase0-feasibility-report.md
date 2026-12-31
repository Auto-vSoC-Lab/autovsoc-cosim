# Phase 0 feasibility report (Hybrid SoC)

Status: Phase 0 evidence collected 2027-01-01; **time-sync async-worker gate FAILED/blocked** (see
`docs/architecture/qemu-systemc-time-sync.md`). No source edits in Phase 0; no QEMU source edits.

## Provenance and environment

| Item | Observed |
|---|---|
| Cosim repo | `D:\Auto-vSoC-Lab\autovsoc-cosim`, branch `feature/hybrid-soc-phase0` from `origin/main` (`86737ec`) + accepted plan docs `c6b62c8` |
| QEMU source | `/home/duoq/autovsoc-src` @ `2187f4bf45a9c68fbcbe7d5dbbf827d96d5758b4` (`v11.2.0-369-g2187f4bf45`), branch `feature/autovsoc-v1`, clean; local = `origin/feature/autovsoc-v1` = GitHub `Auto-vSoC-Lab/qemu` (`feature/autovsoc-v1` and `master`) |
| QEMU rebuild | `ninja -C /home/duoq/autovsoc-build qemu-system-aarch64`; version `11.2.50 (v11.2.0-369-g2187f4bf45)`; timestamp `2026-12-31 19:01:56 UTC` (previous stale binary was `v11.2.0-368-gb39a05ad79-dirty`) |
| WSL toolchain | GCC/G++ `13.3.0` (Ubuntu 24.04), SystemC `2.3.4-Accellera`, C++17 |
| Cosim build | `make clean && make -j4 test` in WSL with repo at `/mnt/d/Auto-vSoC-Lab/autovsoc-cosim`; 5 standalone binaries pass |
| QEMU qtests | `QTEST_QEMU_BINARY=/home/duoq/autovsoc-build/qemu-system-aarch64 AUTOVSOC_SC_BIN=.../build/autovsoc-cosim ./tests/qtest/autovsoc-v1-test`; full suite `37/37 ok`, exit 0; includes `machine-init`, `cpu-probe` and six SystemC qtests |

## CPU and memory evidence

- CPU matrix: `docs/architecture/cpu-backend-matrix.md` (2× A720AE, 2× R52, 2× M85 in one QEMU process; TCG
  limitations recorded; no vendor fidelity/cycle/coherency claim).
- Boundary/ownership: `docs/architecture/qemu-systemc-boundary.md`, `ownership-matrix.md`.
- Memory matrix/backend limit: `docs/architecture/memory-ownership.md` (QEMU RAM default 1 GiB at
  `0x8000_0000`; `RemoteMemory` `<4 GiB` limit; Option B segment partial completion; cache-visibility modes).
- DMA routing/SMMU ownership: `docs/architecture/dma-routing-ownership.md` (canonical 9-stage pipeline,
  QWP-4/D3 pending, walker direct path, timing ownership).

## Known conflicts and decisions

- Spec §7 proposed address map conflicts with actual QEMU/legacy map; current QEMU/legacy map wins until an
  explicit coordinated migration (`07-hybrid-soc-overview.md` §4).
- `qemu_direct`: CPU RAM/fetch bypasses SystemC; no architectural-fabric claim. `QEMU_CLOCK_VIRTUAL` vs
  SystemC `sc_time` are not identical; time-sync prototype failed async worker progress (details in
  `qemu-systemc-time-sync.md`).
- QWP-1..4 (QEMU fork work) are not implemented yet; QWP-1 (proxy + requester_id transport) and QWP-4
  (pre-translated DMA route) are mandatory before Phase 5.5. QWP-2/QWP-3 are conditional.
- QEMU binary provenance resolution done: rebuilt binary matches source HEAD; previous stale/dirty binary must
  not be used for sign-off.

## Deliverables

- `docs/architecture/cpu-backend-matrix.md`
- `docs/architecture/qemu-systemc-boundary.md`
- `docs/architecture/ownership-matrix.md`
- `docs/architecture/memory-ownership.md`
- `docs/architecture/dma-routing-ownership.md`
- `docs/architecture/qemu-systemc-time-sync.md`
- this report

## Release-manifest fields (recorded for future runs)

QEMU repo/commit/version/executable timestamp; SystemC/GCC versions; host OS/arch; cosim commit; profile
(`functional` verified; `timed` async blocked); CPU backend manifest; memory mode `qemu_direct`; SMMU
owner/profile; memory backing owner; enabled subsystems/unsupported features; transaction bypasses; test
commands/results; known open Phase 0 gate (async time sync).

## Risks / TBD

- **Blocker:** async timed jobs cannot progress; Phase 0 time-sync gate is not met. Need scheduler/sync fix
  and evidence before timed fabric/SMMU/Phase 5.5.
- QEMU native device ownership remains; no migration performed. New SystemC groups require QWP patches.
- Vendor TRM details (A720AE/R52/M85, R-Car frequencies) remain `TBD-TRM`.
- TCM 64+64 KiB vs flat 1 MiB SRAM and security SRAM ownership remain open for Phase 9.
