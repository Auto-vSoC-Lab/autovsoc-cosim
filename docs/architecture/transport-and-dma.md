# Transport, DMA and remote-port boundary

Status: implemented (2026-12-31)
Related: `overview.md`, `timing-and-reset.md`, `../register-maps/remote-port.md`.

## 1. External Remote-Port boundary

- The bridge uses the legacy negotiated Remote-Port v4.x busaccess/wires/control path.
  The current QEMU peer advertises no capabilities in HELLO.
- The bundled Remote-Port library supports optional extended capabilities, but this
  bridge does not claim or depend on byte-enable, ATS/PASID, extended-attribute or
  generalized master-ID semantics.
- `master_id` 0/2/3 is a QEMU routing key:
  - 0 = system/generic memory (`sysmem`, HSM/BootCtrl/OTP);
  - 2 = ISP DMA-fabric master view (`isp_mem`);
  - 3 = LDC DMA-fabric master view (`ldc_mem`).
  It is not a generic SMMU StreamID. In current QEMU the ISP/LDC master views sit behind
  the SMMUv3 platform masters with fixed StreamID = fabric master id when translation is
  active; master 0 bypasses the fabric/SMMU.
- IRQ wires device 500 keeps 8 lines in the original order; reset notifications use
  device 90.

## 2. `RegTlmBridge` (MMIO adapter)

Validation order before touching the payload/register model:

1. command must be `TLM_READ_COMMAND` or `TLM_WRITE_COMMAND` → else
   `TLM_COMMAND_ERROR_RESPONSE`;
2. `reg == nullptr`, `data_length != 4`, or `data_ptr == nullptr` →
   `TLM_GENERIC_ERROR_RESPONSE`;
3. byte-enable metadata → `TLM_BYTE_ENABLE_ERROR_RESPONSE`;
4. `streaming_width` neither 0 nor 4 → `TLM_BURST_ERROR_RESPONSE`;
5. unaligned address or out-of-range/overflowing range
   (`size < len || addr < base || addr - base > size - len`) →
   `TLM_ADDRESS_ERROR_RESPONSE`.

Register values are encoded/decoded explicitly little-endian (`bridge_store_le32` /
`bridge_load_le32`). On success the incoming TLM `delay` is preserved and
`TimingParams::reg_access_ns` (zero in Functional profile) is added. Reserved offsets
follow the register model (read 0, writes ignored). `on_access` is invoked after a
successful access.

## 3. `CtrlBridge`

Rejects non-write commands, byte enables, invalid streaming width, `data_length != 4`,
and addresses outside `1..255`. Addresses `1..6` map to module resets through
`ResetController` followed by `update_irqs()`; addresses `7..255` are accepted no-ops
(unchanged historical behavior).

## 4. `RemoteMemory`

- Implements `SecureMemory` over the Remote-Port memory device (master 0).
- `xfer`: zero length returns true without a transaction; null buffer, `addr > 2^32`, or
  `addr + len > 2^32` returns false; transfers are split into 4096-byte chunks; a
  non-`TLM_OK_RESPONSE` chunk stops the transfer and returns false.
- Per-chunk TLM delay is not returned (the `SecureMemory` API is a bool). Any timing is
  modeled by the IP/DMA layer using `TimingParams`.
- `MasterSecureMemory` tags requests with master 2 (ISP) / 3 (LDC) via
  `genattr_extension::set_master_id`.

## 5. `DmaChannel` (common IP DMA abstraction)

- Reads/writes through `SecureMemory*` with configurable chunk size (default 4096, from
  `SocConfig::dma_chunk`).
- Errors: `NullBuffer` (null buffer with `len > 0`), `RangeError` (`addr + len > 2^32`),
  `ConfigError` (null memory), `BusError` (chunk failure). Zero length returns `Ok`
  without a transaction.
- `bytes` counts only fully completed chunks: the bool `SecureMemory` interface cannot
  report intra-chunk progress. A failed transfer never reports success; earlier chunks may
  already be written (no rollback implied).
- `delay` is the modeled `dma_delay(len, TimingParams)` (0 in Functional profile).

## 6. DMA master registry

| Name | qemu_master_id | Role |
|---|---:|---|
| `system` | 0 | generic QEMU memory path |
| `isp` | 2 | QEMU DMA-fabric ISP master |
| `ldc` | 3 | QEMU DMA-fabric LDC master |

Lookup by name in `cosim_top.cpp` wiring; no new masters are added.

## 7. `RemoteOtp`

Implementations of `OtpTarget::read_word(idx, &val)` / `or_bits(idx, bits)` return
`bool`. `RemoteOtp` propagates transfer failures (no substitution of 0); `BootctrlModule`
maps any OTP read/burn failure to the existing `BAD_ARG (5)` result with `RELEASE = 0`.

## 8. Timing/delay ownership

- Register access: `RegTlmBridge` adds `reg_access_ns` to the incoming TLM `delay`.
- IP computation/DMA: measured inside the IP worker with `wait(sc_time)` in Timed
  profile; Functional profile uses zero modeled time.
- No double counting: DMA delay is modeled once in the IP job timing
  (`T_job = T_setup + T_dma_read + T_processing + T_dma_write + T_completion`).
- `RemoteMemory` per-chunk TLM delay is currently discarded (limitation documented in
  `limitations.md`).
