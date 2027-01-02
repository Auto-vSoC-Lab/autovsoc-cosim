# Known limitations and TBDs

Status: implemented baseline (2027-01-01; final reduced hybrid model release)
Related: `overview.md`, `transport-and-dma.md`, `../verification/final-report.md`,
`../verification/hybrid-final-report.md`, `../verification/unsupported-features.md`.

## Fidelity / scope

- No RTL, gate-level or cycle-accurate model; no AXI/ACE/CHI protocol, coherency,
  cache-maintenance or DDR controller model.
- No silicon clock rates or performance claims: `ClockDomainConfig` periods are `TBD`
  (`0.0`, simulation estimates), and all `TimingParams` defaults for the Timed profile
  are simulation-model estimates (`setup=100 ns`, `dma_fixed=50 ns`,
  `dma_bytes_per_sec=1e9`, `process_work_units_per_sec=5e6`, `completion=50 ns`,
  `reg_access=10 ns`).
- No full Arm SMMUv3 translation model; `master_id` is a QEMU routing key (0/2/3), not a
  generic StreamID. SMMU/fabric behavior is POC QEMU-machine behavior.
- Legacy negotiated Remote-Port v4.x busaccess path: no byte enables, ATS/PASID,
  extended attributes or generalized master-ID propagation on the external boundary.
- Clock domains are metadata only (`ClockDomainConfig` names/periods): IPs have no
  `sc_clock`/`sc_in<bool>` clock/reset ports, no clock gating, handshake or backpressure;
  timed arithmetic uses `wait(sc_time)`. The model is not cycle-accurate.
- Single SystemC client per QEMU run.

## Timing model

- Timed profile uses a parameterized approximate formula, not pipeline timing:
  `T_job = T_setup + T_dma_read + T_processing + T_dma_write + T_completion`.
  ISP models per-row DMA/processing waits; LDC models full-frame DMA + dest-pixel
  processing; SIP models setup + read DMA + work units + write DMA + completion.
- `RemoteMemory` discards per-chunk TLM delay; `SecureMemory::read/write` returns bool,
  so exact partial-byte accounting inside a failing chunk is unavailable. `DmaResult`
  counts only completed chunks.
- Timed profile computes into local buffers, waits modeled read/processing/DMA-write
  latency (checking generation after each wait), then commits output and waits completion
  before publishing DONE/result/IRQ. Reset during a modeled wait cancels before pending
  output commit; rows/chunks already committed (ISP per-row) remain (no rollback).
- IPs own DMA timing via `dma_delay()`; `DmaChannel` is constructed without a timing
  pointer so `DmaResult.delay` is not double-computed (it stays available when a caller
  passes timing params).
- A delayed Timed-profile QEMU qtest scenario (polling loop) is a QEMU-side follow-up;
  the SystemC standalone tests cover timed BUSY/completion/IRQ ordering and reset during
  setup/processing/DMA-write/completion phases.

## Model resource limits (not hardware ABI)

- `isp_max_dim = 256`, `isp_max_stride = 1024`, `isp_max_frame_bytes = 1 MiB`,
  `isp_max_pixels = 65536`
- `ldc_max_dim = 256`, `ldc_max_stride = 1024`, `ldc_max_frame_bytes = 1 MiB`
- `sip_max_buf = 4096`, `dma_chunk = 4096`
- Environment values are strictly parsed (negative/trailing characters rejected) and
  clamped to hard maxima (`SocConfig::kHardMax*`: dim ≤ 4096, stride ≤ 1 MiB,
  frame ≤ 16 MiB, pixels ≤ 1 Mi pixels, SIP buffer ≤ 64 KiB, DMA chunk ≤ 64 KiB).
- Rejects map to the existing ERROR status / HSM result code. Configurable through
  `AUTOVSOC_ISP_MAX_DIM`, `AUTOVSOC_ISP_MAX_STRIDE`, `AUTOVSOC_ISP_MAX_FRAME_BYTES`,
  `AUTOVSOC_ISP_MAX_PIXELS`, `AUTOVSOC_LDC_MAX_DIM`, `AUTOVSOC_LDC_MAX_STRIDE`,
  `AUTOVSOC_LDC_MAX_FRAME_BYTES`, `AUTOVSOC_SIP_MAX_BUF`, `AUTOVSOC_DMA_CHUNK`.
- `SocConfig::dma_chunk` is injected into each IP (`set_dma_chunk`).
- `AUTOVSOC_TRACE` is a boolean; `0`/`false`/`off`/`no` disable it.
- LDC loads the full source frame and writes the full destination frame (bounded by
  `ldc_max_frame_bytes`; future tiled/cache extension point).
- Partial output: a failing DMA write can leave already-written guest bytes; the job is
  reported ERROR and never DONE/success (no rollback implied).

## SIP / security

- Key Vault is a host-memory software model (16 slots, max 64-byte keys) with
  `OPENSSL_cleanse` zeroization and RAII cleansing of temporary key/IV/plaintext buffers
  (`SecureBuffer`); no tamper resistance or side-channel model, and no claim of silicon
  security.
- OpenSSL backend is not a hardware implementation. `CryptoEngine::ecdsa_supported()`
  returns `true` unconditionally in this build; capability bit 5 is always advertised.
  No capability-off path is implemented.
- One in-flight command only (no multi-command queue). A command while BUSY is rejected
  without mutating the active job context.
- `hmac_boot()` returns false while a SIP command is Busy/Accepted or the module is in
  Reset; otherwise it reads the Key Vault synchronously. No concurrent SIP command is
  executed while `hmac_boot()` runs.
- BootCtrl remains synchronous and inline in `write_reg(0x08)`; TRNG and SecDebug remain
  header-inline with no timing profile.
- OTP/eFuse is owned by QEMU; OTP transport failures map to `BAD_ARG (5)`.
- TRNG deterministic mode (xorshift64) is a non-production test mode; RNG failure in
  non-deterministic mode is ignored and returns 0.
- Engine wrapper `EngineResult::latency` metadata is not consumed; timing uses
  `TimingParams` instead.

## Hybrid SoC boundary / Phase 0 limitations

- CPU RAM/fetch bypasses SystemC (`qemu_direct`) and no cache-coherency/architectural-fabric claim is made.
- Remote-Port/SystemC uses non-blocking socket processing so async `SC_THREAD` workers progress while QEMU
  runs guest code (verified with timed HSM job; see `qemu-systemc-time-sync.md`). QEMU virtual time and
  SystemC `sc_time` remain independent domains; no synchronized global-clock claim. Functional profile and
  tested timed async progress are verified.
- `RemoteMemory` backend limit is `<4 GiB`; QEMU RAM above 4 GiB needs separately proven backend/transport
  extension.
- QWP-1 (generic proxy, 32/64-bit LOW/HIGH split, requester_id transport) and QWP-4 (master_id=0 direct
  pre-translated route) are implemented in the QEMU fork (`ee0720727c8ff5ec3513a2de6a62d3997ad86e05`) and
  proven by qtests/guest firmware; unregistered Remote-Port master IDs are rejected without memory/MMIO
  access. QWP-2 (new IRQ wires) and QWP-3 (CPU execution/power-state control) are not implemented and not
  required by Phase 5.5; new IP groups beyond SMMU remain non-guest-visible.
- Phase 5.5 guest firmware and bootable slice pass (`docs/verification/phase5.5-report.md`): real AArch64
  guest executes MMIO/DMA/IRQ/verify with SystemC fabric/SMMU/DRAM to QEMU RAM; cache visibility mode is
  `simulation` (no hardware coherency claim); legacy dev500 8-wire IRQ and legacy reset are used.
- Phase 6 camera/CSI/video SRAM models are SystemC test-only/hardware-local (QEMU remains CSI owner at
  `0x22000000`; no guest-visible proxy/IRQ). Scope is bounded reduced camera pipeline; RAW12 support is
  explicit scalar conversion only, no full ISP pipeline or analog PHY fidelity.
- Phase 7 clock/reset/power/PLL/MHU/IRQ-router/timestamp/System-DMAC models are implemented as SystemC core
  libraries and unit-tested; QEMU remains owner of sysctrl/mailbox/GIC/NVIC/generic timers and legacy reset,
  so these models are hardware-local/test-only (no duplicate aperture/state). QWP-3 CPU execution/reset control
  remains unimplemented and returns explicit `UNSUPPORTED`; QWP-2 new IRQ wires remain unimplemented.
- Phase 8 NPU/GPU/DPU/Codec/DSC/eDP/SLC models are reduced SystemC core libraries with unit tests and
  hardware-local/test-only apertures (`npu_sc`..`slc_sc`); QEMU remains owner of guest-visible DPU/CSI.
  No vendor NPU/GPU ISA, codec bitstream, DSC compression algorithm, analog DPU/PHY or cycle-performance
  fidelity; unsupported ops/formats return explicit errors; SLC is performance counters only (no coherency).
- Phase 9 SAIL/SCP models are reduced hardware-local/test-only (`sail_sc`/`scp_sc`); QEMU remains owner of
  R52/M85 CPU execution, safety/SCP SRAM, GIC/NVIC, timers/WDT and mailbox. DCLS is Level 1 abstract
  comparator only (Level 2 real-CPU observation returns explicit `UNSUPPORTED`); TCM layout gap remains;
  Phase 7 MHU/clock/reset/power/PLL/timestamp are reused, no duplicate infrastructure.
- Phase 10 HSIO/peripheral models are reduced hardware-local/test-only (`hsio_sc`/`periph_sc`); QEMU remains
  owner of GPEX/CANFD/LAN9118/I2C/SPI/GPIO/timers/WDT/UART and all existing windows/IRQs. Protocol-level
  abstractions only: no analog PHY/SGMII/PIPE/M-PHY, full PCIe config/MSI-X, UFS backend, CAN waveform, PTP
  servo or host TAP/socket backend; unsupported operations return explicit errors.
- Legacy QEMU master 2/3 route remains active only until the guest writes the SystemC SMMU MMIO block; after
  activation ISP/LDC/SIP use the shared SystemC fabric and master_id=0 direct route. No decoded SMMU context
  cache is implemented; 8/16-bit guest fault handling is covered by QWP-1 host qtests, not firmware data-abort
  vectors.
- `DmaFabric::submit()` is synchronous and processes one request at a time: stage 8 sequences that request's
  bursts per target. `ArbitrationPolicy` is a deterministic standalone WRR primitive covered by unit tests, not
  an end-to-end multi-master target-queue scheduler; `per_master_outstanding` is not enforced and queue counters
  are admission bounds, with `queue_wait_ns = 0`. No concurrent multi-master fairness/contention claim is made.
- Reset-domain CPU resets are queued to vCPU work queues while GIC/peripheral resets execute in the sysctrl
  MMIO handler; simultaneous multi-vCPU traffic during reset is not modeled or tested.
- Reduced MMU-L1 walker requires the full 8 KiB L0 table to fit inside the configured walker window.
- Reduced DRAM mapping accepts `controller_count == 1`, `channels` in `{1,2,4}`, and `banks_per_channel` in
  `{1,2,4}`; other configurations are rejected (no multi-controller interleaving or wider address fields).

## ABI / reset notes

- `CtrlBridge` accepts addresses 1..255; only 1..6 trigger resets (7..255 are no-op
  success).
- HSM/ISP/LDC START/COMMAND clears operation status/busy but preserves latched
  `IRQ_STATUS`; only W1C or reset clears it. BootCtrl clears its IRQ status and digest at
  START.
- `RegTlmBridge` responds to invalid payloads with TLM error statuses (command, generic,
  byte-enable, burst, address); Functional qtest behavior is unchanged.
