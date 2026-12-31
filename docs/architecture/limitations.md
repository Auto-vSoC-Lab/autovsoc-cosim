# Known limitations and TBDs

Status: implemented baseline (2026-12-31)
Related: `overview.md`, `transport-and-dma.md`, `../verification/final-report.md`.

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
- Single SystemC client per QEMU run.

## Timing model

- Timed profile uses a parameterized approximate formula, not pipeline timing:
  `T_job = T_setup + T_dma_read + T_processing + T_dma_write + T_completion`.
  ISP models per-row DMA/processing waits; LDC models full-frame DMA + dest-pixel
  processing; SIP models setup + read DMA + work units + write DMA + completion.
- `RemoteMemory` discards per-chunk TLM delay; `SecureMemory::read/write` returns bool,
  so exact partial-byte accounting inside a failing chunk is unavailable. `DmaResult`
  counts only completed chunks.
- A delayed Timed-profile QEMU qtest scenario (polling loop) is a QEMU-side follow-up;
  the SystemC standalone tests cover timed BUSY/completion/IRQ ordering.

## Model resource limits (not hardware ABI)

- `isp_max_dim = 256`, `isp_max_stride = 1024`
- `ldc_max_dim = 256`, `ldc_max_stride = 1024`, `ldc_max_frame_bytes = 1 MiB`
- `sip_max_buf = 4096`, `dma_chunk = 4096`
- Rejects map to the existing ERROR status / HSM result code. Configurable through
  `AUTOVSOC_ISP_MAX_DIM`, `AUTOVSOC_ISP_MAX_STRIDE`, `AUTOVSOC_LDC_MAX_DIM`,
  `AUTOVSOC_LDC_MAX_STRIDE`, `AUTOVSOC_LDC_MAX_FRAME_BYTES`,
  `AUTOVSOC_SIP_MAX_BUF`, `AUTOVSOC_DMA_CHUNK`.
- LDC loads the full source frame and writes the full destination frame (bounded by
  `ldc_max_frame_bytes`; future tiled/cache extension point).
- Partial output: a failing DMA write can leave already-written guest bytes; the job is
  reported ERROR and never DONE/success (no rollback implied).

## SIP / security

- Key Vault is a host-memory software model (16 slots, max 64-byte keys) with
  `OPENSSL_cleanse` zeroization and RAII cleansing of temporary key buffers; no tamper
  resistance or side-channel model.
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

## ABI / reset notes

- `CtrlBridge` accepts addresses 1..255; only 1..6 trigger resets (7..255 are no-op
  success).
- HSM/ISP/LDC START/COMMAND clears operation status/busy but preserves latched
  `IRQ_STATUS`; only W1C or reset clears it. BootCtrl clears its IRQ status and digest at
  START.
- `RegTlmBridge` responds to invalid payloads with TLM error statuses (command, generic,
  byte-enable, burst, address); Functional qtest behavior is unchanged.
