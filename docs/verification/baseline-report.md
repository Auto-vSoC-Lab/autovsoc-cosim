# Phase 0 — Baseline build/test report

Date: 2026-12-31
Host: Windows 11, WSL2 Ubuntu
Repository: `D:\Auto-vSoC-Lab\autovsoc-cosim` = `/mnt/d/Auto-vSoC-Lab/autovsoc-cosim` @ `6c9adb3` (clean)
WSL build directory: `/home/duoq/autovsoc-cosim-repo-build`
QEMU: `/home/duoq/autovsoc-src` @ `2187f4bf45`, build `/home/duoq/autovsoc-build`
SystemC: 2.3.4-Accellera (system install, `/usr/include/systemc.h`, `-lsystemc`)

## 0. Evidence provenance

- Captured 2026-12-31 in this workspace/WSL session against `autovsoc-cosim` @ `6c9adb3` (clean source) and WSL QEMU
  `/home/duoq/autovsoc-src` @ `2187f4bf45` (`origin/master`), SystemC 2.3.4-Accellera (system install).
- Binaries: `/home/duoq/autovsoc-cosim-repo-build/autovsoc-cosim` (SHA-256
  `8c3ec5f59076ba8645f7430b0fdfc2b9133349799e081c68dadd94026f3c49c4` after the rebuild in this session; changes when
  code changes); qtest binary `/home/duoq/autovsoc-build/tests/qtest/autovsoc-v1-test`; QEMU binary
  `/home/duoq/autovsoc-build/qemu-system-aarch64`.
- Reproduced in the current worktree: build, `make test`, and the six SystemC qtests in §3 all ran in this session.
  The QEMU checkout lives in WSL, not in the Windows workspace; outputs were captured in the session transcript, not
  stored as separate log artifacts.
- `docs/` and `tests/vectors/` are new untracked files relative to `6c9adb3`; do not treat Phase 0 as committed
  evidence until they are tracked/reproduced by CI.

## 1. Baseline build

Command:

```bash
make -C /mnt/d/Auto-vSoC-Lab/autovsoc-cosim \
     BUILD=/home/duoq/autovsoc-cosim-repo-build -j4
```

Observed (rebuilt after repo cleanup; `cosim_top.o` and `rp_*.o` were already up to date):

```text
g++ ... -c src/bootctrl_module.cpp -o .../bootctrl_module.o
g++ ... -c src/crypto_engine.cpp   -o .../crypto_engine.o
g++ ... -c src/hsm_module.cpp      -o .../hsm_module.o
g++ ... -c src/key_vault.cpp       -o .../key_vault.o
g++ ... -o /home/duoq/autovsoc-cosim-repo-build/autovsoc-cosim -lsystemc -lssl -lcrypto -lpthread
```

Result: exit 0; no compiler warnings in captured output; binary produced at
`/home/duoq/autovsoc-cosim-repo-build/autovsoc-cosim`.
Launch form verified: `./build/autovsoc-cosim <unix-socket-path>` (`sc_main` returns 2 without argument).

## 2. Baseline unit/KAT test

Command:

```bash
make -C /mnt/d/Auto-vSoC-Lab/autovsoc-cosim \
     BUILD=/home/duoq/autovsoc-cosim-repo-build test
```

Observed output (after compiling `tests/test_secure.cpp` and linking `test_secure`):

```text
        SystemC 2.3.4-Accellera --- Apr 22 2024 14:54:19
        Copyright (c) 1996-2022 by all Contributors,
        ALL RIGHTS RESERVED
ALL SECURE SYSTEMC TESTS PASSED
```

Result: exit 0. `tests/test_secure.cpp` is the only test binary; it covers secure modules
(`HsmModule`, `CryptoEngine`, `KeyVault`, `TrngModule`, `SecdebugModule`, `BootctrlModule`) and contains no
ISP/LDC or timing/DMA tests.

## 3. Baseline QEMU SystemC qtest run

Environment:

```bash
export QTEST_QEMU_BINARY=/home/duoq/autovsoc-build/qemu-system-aarch64
export AUTOVSOC_SC_BIN=/home/duoq/autovsoc-cosim-repo-build/autovsoc-cosim
```

Command (filtered SystemC co-simulation tests; qtest test paths carry the `/aarch64/` prefix):

```bash
/home/duoq/autovsoc-build/tests/qtest/autovsoc-v1-test \
  -p /aarch64/autovsoc-v1/secure-systemc-smoke \
  -p /aarch64/autovsoc-v1/secure-systemc-full \
  -p /aarch64/autovsoc-v1/secure-systemc-boot-negative \
  -p /aarch64/autovsoc-v1/video-systemc \
  -p /aarch64/autovsoc-v1/video-systemc-pipeline \
  -p /aarch64/autovsoc-v1/all-systemc
```

Observed results (all passed, no skips):

| # | Test path | Result |
|---:|---|---|
| 1 | `/aarch64/autovsoc-v1/secure-systemc-smoke` | `ok` |
| 2 | `/aarch64/autovsoc-v1/secure-systemc-full` | `ok` |
| 3 | `/aarch64/autovsoc-v1/secure-systemc-boot-negative` | `ok` |
| 4 | `/aarch64/autovsoc-v1/video-systemc` | `ok` |
| 5 | `/aarch64/autovsoc-v1/video-systemc-pipeline` | `ok` |
| 6 | `/aarch64/autovsoc-v1/all-systemc` | `ok` |

Note: the qtest binary uses `AUTOVSOC_SC_BIN` when set; its built-in fallback
`/home/duoq/autovsoc-cosim-build/autovsoc-cosim` was refreshed to the current build during environment setup.

## 4. Golden vectors captured (pre-refactor ISP/LDC)

Generated with the unmodified baseline `IspModule` and `LdcModule` using `SimpleMemory`, by
`D:\Auto-vSoC-Lab\plans\tools\gen_phase0_vectors.cpp`:

```bash
g++ -std=c++17 -O2 -I/mnt/d/Auto-vSoC-Lab/autovsoc-cosim/include \
    -o /tmp/gen_phase0_vectors /mnt/d/Auto-vSoC-Lab/plans/tools/gen_phase0_vectors.cpp \
    -lsystemc -lpthread
/tmp/gen_phase0_vectors /mnt/d/Auto-vSoC-Lab/autovsoc-cosim/tests/vectors
```

Stored in `tests/vectors/` (layout/details in `tests/vectors/README.md`):

| Vector | Size | SHA-256 |
|---|---:|---|
| `isp_passthrough_src.bin` | 32 B | `ca451c80a86a06fa35eba09e0ab03c31f28910524e41c3c411bdc52cd860a854` |
| `isp_passthrough_dst.bin` | 32 B | `00078f01f6a6771bad73a8ccf76363b07410a42b47ddbebae884f555912edcde` |
| `isp_rgb2argb_src.bin` | 60 B | `b0bb2af2d0b5220aa9747cbb0658f75640d7a440f217e2b15518cde358cc5538` |
| `isp_rgb2argb_dst.bin` | 72 B | `22d5eea21483367f9de840d45607bb4b9686074962e447f54358cc00ab536368` |
| `ldc_identity_src.bin` | 192 B | `ff361040888dd5ed42f7502a08c086bd7caf54cb0888d6de41a21b23d6814ea4` |
| `ldc_identity_dst.bin` | 192 B | `ff361040888dd5ed42f7502a08c086bd7caf54cb0888d6de41a21b23d6814ea4` |
| `ldc_radial_src.bin` | 192 B | `ff361040888dd5ed42f7502a08c086bd7caf54cb0888d6de41a21b23d6814ea4` |
| `ldc_radial_dst.bin` | 192 B | `05a2c5c18389ea3e08da112a676cf6ee3f1575d1e86bfdaab58d15b7f7dfa159` |

Sanity checks performed: RGB888→ARGB8888 first pixel bytes are `[B,G,R,0xff]`; ISP destination row padding is
`00`; source padding bytes (`0xaa`/`0x55`) are ignored; LDC identity visible bytes equal source visible bytes.

## 5. Notes / TBDs recorded at baseline

- All current IP jobs are synchronous inside the MMIO register write; default profile must stay
  completion-visible at zero simulated time for qtest read-after-write compatibility.
- Timing parameters and clock frequencies are unknown hardware values: `TBD`, configurable simulation estimates.
- No cycle accuracy, AXI/ACE/CHI, SMMU translation or security-certification claims are made by this model.
