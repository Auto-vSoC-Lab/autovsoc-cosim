# Phase 5.5 bootable hybrid vertical slice report

Status: **PASS** (2027-01-01). Evidence contract is recorded in this report and `hybrid-final-report.md`.

## Provenance

- QEMU fork commit (final review-fix regression): `ee0720727c8ff5ec3513a2de6a62d3997ad86e05` on
  `master`/`feature/autovsoc-v1` (`23090de879d4a3f96c4ae5e1c129612d643dd7d1` QWP-1/QWP-4 plus the guest
  sysctrl domain CPU-reset race fix, fail-closed unknown master_id for RAM/MMIO and generated map header).
  Initial Phase 5.5 run used `23090de879d4a3f96c4ae5e1c129612d643dd7d1`.
- QEMU build: `/home/duoq/autovsoc-build/qemu-system-aarch64` rebuilt from the commit above.
- cosim Remote-Port fork submodule commit: `75ca81c2f67b392b4346306b381c0ff5c2a7597e`
  (`CAP_BUSACCESS_EXT_REQUESTER_ID=5` codec extension).
- Firmware toolchain: Arm GNU Toolchain `aarch64-linux-gnu-gcc` 13.3.1.
- SystemC 2.3.4-Accellera; manifest version `1`; QEMU compatibility header
  `include/hw/arm/autovsoc/autovsoc-v1.h`.
- Profile modes exercised: `functional` and `timed`; CPU memory mode `qemu_direct`; cache visibility
  `simulation`.

## QWP gates

| QWP | Status | Evidence |
|---|---|---|
| QWP-1 generic proxy + requester transport | **PASSED** | `tests/qtest/autovsoc-v1-test.c`: `qwp1-smmu-mmio` (32-bit LOW/HIGH pair, 64-bit guest split, commit-on-HIGH/snapshot, INCOMPLETE_PAIR, bad opcode, busy poll, APP reset, 8-bit rejection, legacy dev 1–6), `qwp1-cap-off-fallback` (`-global autovsoc-rport.requester-cap=off` legacy layout fallback). Guest firmware `functional` scenario proves distinct APP vCPU requester IDs (CPU1 HIGH without LOW gets INCOMPLETE_PAIR without consuming CPU0's staged LOW; CPU1 reads cleared global instead of CPU0 snapshot) and split 64-bit accesses keep one ID. |
| QWP-4 pre-translated/direct DMA route | **PASSED** | Option A: master_id 0 has no `master_as` mapping in QEMU, so `rp_handle_remote_access` routes dev20 directly to `address_space_memory` (source proof: `hw/misc/autovsoc-rport.c`). qtest `qwp4-pretranslated-dma` denies all QEMU DMA-fabric masters (DENY_MASK=0x1f) and still runs SystemC SMMU/ISP DMA with correct output and QEMU fabric `FAULT_STATUS=0`; error path/unmapped target also leaves QEMU fabric fault status 0. Guest firmware exercises the same route for ISP/LDC/SIP. |
| QWP-2 new IRQ wires | Not required (not implemented) | Guest IRQ mode uses legacy dev500 8-wire ISP completion IRQ through AP GICv3 SPI 10 (INTID 42); SMMU fault status is polled through guest MMIO. |
| QWP-3 CPU state/reset control | Not required (not implemented) | Reset/cancellation uses legacy dev90/APP sysctrl reset; QEMU continues after reset. SystemC power domains remain separately owned (Phase 7). |

## Executed commands and results

Build:

```sh
cd /mnt/d/Auto-vSoC-Lab/autovsoc-cosim
make clean && make -j4 test
cd firmware/hybrid_slice && make clean all
```

- Standalone test binaries: **19/19 pass** (`test_common`, `test_secure`, `test_isp`,
  `test_ldc`, `test_sip`, `test_platform`, `test_manifest_drift`, `test_memory`, `test_fabric`,
  `test_smmu`, `test_dram`, `test_camera_pipeline`, `test_system_control`, `test_npu`,
  `test_display`, `test_sail`, `test_scp`, `test_hsio`, `test_peripheral`).
- QEMU qtests: **41/41 pass** (37 legacy + `qwp1-smmu-mmio`, `qwp1-cap-off-fallback`,
  `qwp4-pretranslated-dma`, `rport-unknown-master-id`), `VERSION=v11.2.0-373-gee0720727c` built from final QEMU commit above.
- Phase 5.5 e2e harness:

```sh
QEMU_BIN=/home/duoq/autovsoc-build/qemu-system-aarch64 \
AUTOVSOC_SC_BIN=/mnt/d/Auto-vSoC-Lab/autovsoc-cosim/build/autovsoc-cosim \
python3 tests/e2e/test_hybrid_slice.py --manifest /tmp/phase55-manifest.json
```

Result: `functional: PASS (15 deterministic runs)`; `timed_reset: PASS (15 deterministic runs)`;
guest result `SLICE_RESULT PASS`; repeat runs byte-identical guest UART output (run with
`python3 tests/e2e/test_hybrid_slice.py --repeat 15` on QEMU `ee0720727c8ff5ec3513a2de6a62d3997ad86e05`).

### Guest firmware scenarios (real AArch64 instructions under QEMU TCG)

The firmware (`firmware/hybrid_slice/`) boots both APP CPUs at EL3, drops to non-secure EL1,
initializes UART/LDC/ISP/SIP/SMMU drivers from guest instructions, and verifies results from guest
code. Host harness only loads firmware/mode files, launches QEMU + cosim, and reads UART result
markers.

Functional scenario markers (all present):

- `GUEST_HSM_VERSION=0x0000000000010000`: guest MMIO version read through legacy proxy group.
- `SMMU_BYPASS_READY`: guest programs STRTAB/context records in DRAM (`DSB SY`), issues
  `SMMU_INV_CMD` LOW→HIGH, polls `SMMU_INV_STATUS`.
- `LDC_JOB_OK`, `SIP_JOB_OK`, `ISP_BYPASS_OK`: guest-driver jobs through SystemC fabric →
  SystemC SMMU → DRAM/MemoryService → `QemuRamBackend` → QEMU guest RAM; guest verifies output bytes
  and golden SHA-256 digest.
- `SMMU_FAULT_SNAPSHOT_OK`: SMMU disabled fault, fault record fields, per-vCPU requester snapshot
  isolation (CPU0 snapshot survives CPU1 W1C), snapshot release.
- `SMMU_NONIDENTITY_OK`: non-identity IOVA→PA translation (IOVA `0x90000000/0x90001000` → PA
  `0x80020000/0x80021000`), expected output at translated PA, identity/aliased address sentinel
  unchanged.
- `SMMU_TLB_INVALIDATION_OK`: leaf change without invalidation returns stale TLB mapping; RANGE
  invalidation after completion uses new mapping.
- `SMMU_INV_ERROR_PATHS_OK`: BAD_OPCODE, RANGE_WRAP, BAD_PAGES, UNKNOWN_STREAM and valid recovery
  with no partial side effects.
- `SMMU_FAULT_NOSIDE_EFFECT_OK`: read-only leaf write denial → `PERMISSION_DENIED`, destination
  sentinels unchanged, no done/stale IRQ; restore works.
- `GUEST_IRQ_OK`: GICv3 guest vector/handler receives legacy dev500 ISP completion IRQ (SPI 10 /
  INTID 42), reads status, W1C clears, acknowledges EOI, verifies no duplicate/stale IRQ and output
  bytes.

Timed/reset scenario markers:

- `TIMED_SMMU_READY`, `ASYNC_TIMED_PROGRESS_OK`: timed SIP command reports BUSY, guest keeps polling
  while SystemC SC_THREAD worker progresses, completion/digest/IRQ observed.
- `APP_RESET_TRIGGER`, `RESET_CANCEL_OK`: guest starts a timed ISP job, resets APP domain through
  sysctrl; after reboot guest verifies ISP/SMMU status/IRQ cleared and destination sentinel untouched.
- `POST_RESET_OK`: reinitializes SMMU, runs timed ISP job to completion with IRQ, verifies output.

## Run manifest (recorded)

- Model/manifest schema version 1; address-map header generated from `configs/soc_address_map.json`.
- QEMU commit/binary: `ee0720727c8ff5ec3513a2de6a62d3997ad86e05`, version
  `11.2.50 (v11.2.0-373-gee0720727c)`.
- SystemC/GCC: SystemC 2.3.4-Accellera, GCC 13.3.0, firmware GCC 13.3.1.
- Profile: `functional` and `timed`; CPU memory mode `qemu_direct`.
- Cache visibility mode: `simulation`; cache-maintenance operations modeled: none; skipped/assumed:
  QEMU backend memory semantics; explicit no-hardware-coherency statement.
- Time-sync policy: Phase 0 non-blocking socket policy; async timed worker progress verified; QEMU
  virtual clock and SystemC time remain independent domains (no global synchronized-time claim).
- Enabled slice devices: HSM/SIP, ISP, LDC, SystemC SMMU guest MMIO (`0x22300000`, dev 100), AP GICv3
  legacy IRQ route.
- Known bypasses: CPU direct RAM/fetch bypasses SystemC; no hardware cache coherency modeled.
- Host harness audit: `tests/e2e/test_hybrid_slice.py` performs no guest MMIO/DMA register
  operations; only QEMU/cosim launch, loader inputs, and UART result collection.

## Compatibility / limitations disclosure

- Before the guest touches the SystemC SMMU MMIO block, the legacy QEMU SMMUv3/DMA-fabric route for
  ISP/LDC/SIP (master IDs 2/3) remains active so legacy qtests remain unchanged. The first write to
  the SystemC SMMU block (QWP-1 group dev 100) activates the migrated SystemC fabric route and
  QemuRamBackend master_id=0 direct route. The guest firmware programs the SMMU block before any
  IP DMA, so every slice transaction uses the migrated path.
- Guest context records are read from guest RAM on translation; an optional decoded context cache is
  not implemented (TLB still caches pages and enforces generation tags). RANGE/CONTEXT/ALL
  invalidation semantics are implemented.
- 8/16-bit/unaligned negative MMIO tests are exercised by QWP-1 host qtests; the bare-metal firmware
  exercises aligned 32-bit LOW/HIGH and native 64-bit guest accesses. No 8/16-bit guest data-abort
  vector test is included.
- QWP-2 (new IRQ wires) and QWP-3 (CPU execution/power-state control) are not implemented and not
  required by this slice.
- No Linux/RTOS driver completeness, cycle accuracy, hardware cache coherency, or ARM SMMUv3
  compliance claim.
