# CPU backend matrix (Phase 0 evidence)

Status: Phase 0 audit/evidence (2027-01-01). Source of truth: rebuilt QEMU `feature/autovsoc-v1` at
`2187f4bf45a9c68fbcbe7d5dbbf827d96d5758b4` (`v11.2.0-369-g2187f4bf45`).

All six CPUs execute in one QEMU process under TCG; there is no multi-QEMU time coordinator. The matrix is
descriptive of the current QEMU models, not a vendor-fidelity or cycle-accuracy claim.

| Domain | QEMU model / backend | Cores | Evidence | Known gaps / capability-manifest notes |
|---|---|---:|---|---|
| APP | `cortex-a720ae` TCG (`target/arm/tcg/cpu64.c`) | 2 | `autovsoc-v1-test -p machine-init` enumerates 2× `cortex-a720ae-arm-cpu`; `cpu-probe` writes `0xb0/0xb1` and reads DRAM | Not vendor-certified; hardcoded ID registers; `SCTLR_EL3` copied from A710; PMUv3p5 vs PMUv3p7; SVE 128-bit; no DSU/CMN internals; caches not a hardware model. |
| SAIL | `cortex-r52` TCG (`target/arm/tcg/cpu32.c`) | 2 | `machine-init` enumerates 2× `cortex-r52-arm-cpu`; `cpu-probe` writes `0x52/0x53` | Fork-specific R52 model, not R5; behavioral TCG; no vendor TRM validation; no DCLS/lockstep hardware (DCLS is abstract comparator in plan). |
| Security | `cortex-m85` TCG via armv7m + NVIC | 1 | `cpu-probe` writes `0x86`; `machine-init` verifies armv7m/NVIC objects | PACBTI not implemented (reported no-PACBTI); caches not implemented (`CLIDR=0`); current flat 1 MiB SRAM vs 64+64 KiB TCM target. |
| SCP | `cortex-m85` TCG via armv7m + NVIC | 1 | `cpu-probe` writes `0x85`; `m85-irq` qtest passes | Same M85 caveats; mailbox/sysctrl are QEMU devices; no SystemC power/clock/PLL/PVT model yet. |

## Rebuild and test evidence

- QEMU source HEAD: `2187f4bf45a9c68fbcbe7d5dbbf827d96d5758b4`, branch `feature/autovsoc-v1`, clean, matches
  `origin/feature/autovsoc-v1` and GitHub `Auto-vSoC-Lab/qemu`.
- Rebuild command: `ninja -C /home/duoq/autovsoc-build qemu-system-aarch64` (incremental rebuild from source
  HEAD; binary timestamp 2026-12-31 19:01:56 UTC).
- Rebuilt binary: `QEMU emulator version 11.2.50 (v11.2.0-369-g2187f4bf45)` — no longer stale/dirty.
- Baseline: `machine-init`, `cpu-probe`, six SystemC qtests and full `autovsoc-v1-test` 37/37 pass with fresh
  `build/autovsoc-cosim` and rebuilt QEMU; 5 standalone cosim test binaries pass after clean build.

## Capability-manifest fields

Each `ProcessorDomain` descriptor records: domain, QEMU model/backend kind, core count, MPIDR/affinity,
architecture profile, implemented/unsupported ID registers, cache/PACBTI/PMU/SVE limitations, reset
vector/boot image and memory bypass (`qemu_direct`). Unsupported operations return explicit
`UNSUPPORTED`; the manifest never claims vendor fidelity, cycle accuracy, cache coherency or hardware
lockstep.
