# Remote-Port bridge, memory and control contract (baseline)

Source of truth: `src/bridge_tlm.h`, `src/cosim_top.cpp`, `README.md`.
QEMU counterpart: `include/hw/misc/autovsoc-rport.h`, `hw/misc/autovsoc-rport.c`,
`include/hw/arm/autovsoc/autovsoc-v1.h`, `hw/arm/autovsoc/autovsoc-v1-soc.c`,
`tests/qtest/autovsoc-v1-test.c`, `docs/system/arm/autovsoc-v1.rst`.

## Remote-Port identifiers

| Constant | Value | Meaning |
|---|---:|---|
| `RP_DEV_HSM` | 1 | HSM/SIP proxy target |
| `RP_DEV_TRNG` | 2 | TRNG proxy target |
| `RP_DEV_SECDEBUG` | 3 | SecDebug proxy target |
| `RP_DEV_BOOTCTRL` | 4 | BootCtrl proxy target |
| `RP_DEV_ISP` | 5 | ISP proxy target |
| `RP_DEV_LDC` | 6 | LDC proxy target |
| `RP_DEV_MEM` | 20 | guest memory slave target (`remoteport_tlm_memory_master` proxies to it in QEMU) |
| `RP_DEV_CTRL` | 90 | module reset control target |
| `RP_WIRES_DEV` | 500 | interrupt wire device |

IRQ wire numbers on device 500: 0 HSM done, 1 HSM error, 2 HSM alert, 3 TRNG, 4 SecDebug, 5 BootCtrl,
6 ISP, 7 LDC (`RP_IRQ_NUM = 8`). Identical to QEMU `AUTOVSOC_RPORT_IRQ_*`.

## `RegTlmBridge<REGMOD>`

- Constructor: `RegTlmBridge(sc_module_name, REGMOD *reg, uint64_t base, uint64_t size, std::function<void()> on_access = nullptr)`;
  registers a `tlm_utils::simple_target_socket` `sk` and binds `b_transport`.
- Validation (before touching the payload/register model):
  - command must be exactly `TLM_READ_COMMAND` or `TLM_WRITE_COMMAND` → otherwise `TLM_COMMAND_ERROR_RESPONSE`;
  - `reg` null, `data_length != 4`, or `data_ptr == nullptr` → `TLM_GENERIC_ERROR_RESPONSE`;
  - any byte enable (`byte_enable_ptr != null` or `byte_enable_length != 0`) → `TLM_BYTE_ENABLE_ERROR_RESPONSE`;
  - `streaming_width` neither 0 nor 4 → `TLM_BURST_ERROR_RESPONSE`;
  - unaligned address or out-of-range/overflowing range (`size < len || addr < base || addr - base > size - len`)
    → `TLM_ADDRESS_ERROR_RESPONSE`.
- Dispatch: read → `uint32_t v = reg->read_reg(off); memcpy(data, &v, 4)`; write →
  `memcpy(&v, data, 4); reg->write_reg(off, v)`.
- On success sets `TLM_OK_RESPONSE`, calls `on_access()` (top uses it to refresh IRQ wires), and adds
  `SC_ZERO_TIME` to `delay` (`delay += SC_ZERO_TIME`, preserving caller delay).
- 32-bit little-endian register values; 4-byte aligned offsets; reserved offsets handled by the register model
  (`read_reg` returns 0, `write_reg` ignores).
- The ABI register values are little-endian, but the bridge uses host-endian `memcpy` for the 4-byte value;
  this relies on a little-endian host. Explicit little-endian load/store is still a Phase 1 hardening item.

## `CtrlBridge`

- Target socket `sk`, callback `std::function<void(uint32_t)> on_reset`.
- Rejects non-write commands (`TLM_COMMAND_ERROR_RESPONSE`), byte enables (`TLM_BYTE_ENABLE_ERROR_RESPONSE`),
  streaming width neither 0 nor 4 (`TLM_BURST_ERROR_RESPONSE`), and `data_length != 4` or address outside
  `1..255` (`TLM_ADDRESS_ERROR_RESPONSE`).
- Calls `on_reset(addr)` (top: `reset_module(id)` mapping IDs 1..6 to module reset + `update_irqs()`),
  then `TLM_OK_RESPONSE`, `delay += SC_ZERO_TIME`. Addresses 7..255 are accepted and are a no-op in `reset_module`.

## `RemoteMemory`

- `RemoteMemory(sc_module_name, uint16_t master_id = 0)` implements `SecureMemory` (`read`/`write` bool) and
  exposes `simple_initiator_socket init_sock` bound to `mm_mem.sk`.
- `xfer(addr, buf, len, is_write, master_id)`:
  - chunks `len` into `chunk = 4096` byte transactions;
  - sets `genattr_extension::set_master_id(master_id)`;
  - builds `tlm_generic_payload`: command read/write, address, data ptr, `data_length = n`,
    `streaming_width = n`, `byte_enable_ptr = nullptr`, `byte_enable_length = 0`, `dmi_allowed = false`;
  - calls `init_sock->b_transport(trans, delay)` with `delay = SC_ZERO_TIME`; returns false on any response
    other than `TLM_OK_RESPONSE`;
  - zero length returns true without a transaction; null buffer or `addr + len > 2^32` returns false;
  - per-chunk TLM delay is discarded (not accumulated) because `SecureMemory` returns only `bool`.
- `SecureMemory::read/write()` return only `bool`; exact partial-byte accounting inside a failing transaction is not
  available from the interface. Any `DmaResult.bytes` accounting must count only fully completed chunks (or the
  memory interface must be extended).
- `read_as`/`write_as` allow explicit master ID; `MasterSecureMemory(base, master_id)` forwards
  `SecureMemory::read/write` with its fixed master ID.
- Top-level views: `sysmem` master 0 (HSM, BootCtrl, OTP, general), `isp_mem` master 2, `ldc_mem` master 3.
- QEMU lookup: `master_id` from busaccess body offset 36 → `master_as` list → `autovsoc_dma_fabric_master_as()`;
  unknown/absent → `address_space_memory`. Only ISP(2)/LDC(3) registered; fixed SMMUv3 platform StreamID equals
  fabric master ID when translation is active (POC, `platform_masters=true`).

## `RemoteOtp`

- `OtpTarget` implementation over `RemoteMemory` (master 0) using QEMU OTP window `0x2410_0000`:
  - `read_word(idx, &val)`: write `idx` to `0x24100004`; read `0x24100000`; returns false if either transfer fails.
  - `or_bits(idx, bits)`: write `bits` to `0x24100000`; write `idx` to `0x24100004`; write `1` to `0x24100008`
    (BURN); returns false if any write fails.
- Failure behaviour: transfer failures are propagated to `BootctrlModule`, which maps them to `BAD_ARG (5)` and
  never reports PASS.
- OTP/eFuse remains owned by QEMU, not SystemC.

## Transport boundary

- The bundled Remote-Port library includes optional capability/extended-layout support
  (`third_party/libsystemctlm-soc/libremote-port/remote-port-tlm.cc`, `remote-port-proto.h`), but the current QEMU
  peer advertises no capabilities in HELLO and negotiates the legacy v4.x busaccess layout.
- This bridge intentionally does not claim or depend on extended byte-enable, ATS/PASID, attribute, or generalized
  master-ID semantics. Do not describe the library/protocol itself as unable to support extensions; state only what
  the current QEMU peer negotiation and bridge implementation use.
- `master_id` 0/2/3 is a QEMU routing key, not a generic SMMU StreamID.
- SystemC may use TLM-2.0 internally; the external boundary keeps the current Remote-Port behaviour.

## Remaining gaps to fix in Phase 1

- Explicit little-endian load/store for 32-bit register values (currently host-endian `memcpy`).
- Configurable register-access delay in `RegTlmBridge` (currently `SC_ZERO_TIME` only).
- Common `DmaChannel` wrapper around `SecureMemory` with checked range, chunk accounting, timing delay, and trace
  events; keep the 4096-byte chunk default and `genattr_extension` master ID routing.
- Preserve the existing `SecureMemory` byte-accounting limitation until the interface is extended or a chunk-count
  contract is defined.
