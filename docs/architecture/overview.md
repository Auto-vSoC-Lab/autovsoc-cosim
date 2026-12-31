# Final architecture (Auto-vSoC v1 SystemC TLM backend)

Status: implemented (2026-12-31, Phases 1–5 complete; all standalone tests and 37 QEMU
autovsoc-v1 qtests pass)
Related: `current-state.md`, `terminology.md`, `timing-and-reset.md`, `transport-and-dma.md`,
`limitations.md`, `../register-maps/*.md`, `../ip-specs/*.md`.

## 1. Logical layers

```text
+--------------------------------------------------------------+
| QEMU autovsoc-v1 (CPU / board / proxy windows / OTP device)  |
+--------------------------------------------------------------+
        | Unix socket, Remote-Port v4.x busaccess/wires/ctrl
        v
+--------------------------------------------------------------+
| Layer A — Adapter (src/bridge_tlm.h)                         |
|   RegTlmBridge (MMIO target, validation, little-endian,      |
|                 optional register-access delay)              |
|   CtrlBridge (RP_DEV_CTRL reset notification)                |
|   RemoteMemory / MasterSecureMemory / RemoteOtp              |
+--------------------------------------------------------------+
        | TLM target sockets, SecureMemory, on_irq_change
        v
+--------------------------------------------------------------+
| Layer B — SoC infrastructure (include/src/infrastructure/)   |
|   SocConfig (profile, limits, timing params, trace)          |
|   DeviceMap (RP IDs, MMIO bases/sizes)                       |
|   ResetController (device id -> reset callback)              |
|   ClockDomainConfig (TBD periods)                            |
+--------------------------------------------------------------+
        | read_reg/write_reg, DmaChannel, IrqController
        v
+--------------------------------------------------------------+
| Layer C — Hardware IP subsystems (include/src/ips/)          |
|   ISP: register bank, job controller, stages, DMA, timing,   |
|        IRQ                                                       |
|   LDC: register bank, job controller, coordinate generator,  |
|        bilinear sampler, DMA, timing, IRQ                        |
|   SIP: register bank, command scheduler (one in-flight),    |
|        SHA/AES/HMAC/ECDSA engines, Key Vault, DMA, timing,   |
|        IRQ (external QEMU-facing class name: HsmModule)      |
|   Common helpers: IpJobState/IpGeneration, IrqController,    |
|   DmaChannel, RegisterDesc, TraceSink, DmaMasterRegistry     |
+--------------------------------------------------------------+
        | algorithm/backend calls only
        v
+--------------------------------------------------------------+
| Layer D — Functional backends                                |
|   CryptoEngine/OpenSSL (SHA-256, HMAC, AES-CTR, AES-CMAC,     |
|   ECDSA P-256, RNG)                                          |
+--------------------------------------------------------------+

Unchanged separate devices (not SIP): TrngModule, SecdebugModule,
BootctrlModule (+ RemoteOtp) — header-inline/synchronous as before.
```

## 2. Component mapping (current → target)

| Baseline (Phase 0) | Final (2026-12-31) |
|---|---|
| Inline `IspModule` (`include/isp_module.h`) | `include/ips/isp/{isp_registers,isp_stage,isp_pipeline,isp_ip}.h`, `src/ips/isp/*.cpp`; `include/legacy/isp_module.h` compatibility wrapper |
| Inline `LdcModule` (`include/ldc_module.h`) | `include/ips/ldc/{ldc_registers,ldc_coordinate,ldc_interpolation,ldc_ip}.h`, `src/ips/ldc/*.cpp`; `include/legacy/ldc_module.h` wrapper |
| `HsmModule` + `KeyVault` (`include/hsm_module.h`, `src/hsm_module.cpp`, `src/key_vault.cpp`) | `include/ips/sip/{sip_registers,sip_scheduler,key_vault,sip_ip}.h`, `include/ips/sip/engines/*.h`, `src/ips/sip/*.cpp`, `src/ips/sip/engines/*.cpp`; `include/legacy/hsm_module.h` and `include/legacy/key_vault.h` wrappers |
| Flat crypto/device/common headers at `include/*.h` | `include/ips/sip/engines/crypto_engine.h` (+ sha/aes/ecdsa/engine_result), `include/common/secure_mem.h`, `include/devices/{trng,secdebug,bootctrl}_module.h`; old names available as `include/legacy/*` wrappers (`-Iinclude/legacy`) |
| Monolithic `src/bridge_tlm.h` | Hardened adapter header (validation, little-endian, delay, OTP failure propagation) |
| `src/cosim_top.cpp` with literals | Composition/binding using `SocConfig`, `DeviceMap`, `DmaMasterRegistry`, `ResetController`, `TraceSink`, `on_irq_change` callbacks |
| No common helpers | `include/common/*`, `include/infrastructure/*`, `src/common/*`, `src/infrastructure/*` |
| `test_secure` only | `test_common`, `test_isp`, `test_ldc`, `test_sip`, `test_secure` |

### Legacy include-path migration

Old flat headers remain available only as thin wrappers in `include/legacy/` (Makefile adds
`-Iinclude/legacy`): `hsm_module.h` → `ips/sip/sip_ip.h`, `isp_module.h`/`ldc_module.h` →
`ips/{isp,ldc}/*_ip.h`, `key_vault.h` → `ips/sip/key_vault.h`, `secure_mem.h` →
`common/secure_mem.h`, crypto engine headers → `ips/sip/engines/*`, and TRNG/SecDebug/BootCtrl →
`devices/*`. New code includes canonical paths; external builds using legacy names must add
`-Iinclude/legacy`.

## 3. Layer boundaries

- IP (`include/ips/**`, `src/ips/**`), common (`include/common`, `src/common`) and
  infrastructure (`include/infrastructure`, `src/infrastructure`) code includes no
  Remote-Port or `bridge_tlm.h` headers (verified by grep).
- `cosim_top.cpp` contains composition/binding/control callbacks only.
- Remote-Port-specific code lives in `src/bridge_tlm.h`.
- `HsmModule` remains the canonical QEMU-facing class name and public API; internally it
  is the SIP subsystem (`SipModule = HsmModule` alias).

## 4. Profiles and completion

- **Functional (default)**: START/COMMAND executes through the common fast path; when
  the register write returns, output memory, status/result, IRQ status and IRQ wire are
  already updated so the next MMIO read observes completion (no polling, no extra
  `sc_start()`).
- **Timed (opt-in, `AUTOVSOC_PROFILE=timed`)**: START/COMMAND latches an immutable job
  context, sets BUSY/busy bit, returns; a worker thread executes with modeled waits
  (`T_job = T_setup + T_dma_read + T_processing + T_dma_write + T_completion`) and
  publishes result/status/IRQ on completion. Reset bumps the generation counter and
  discards stale completions.
- IRQ wires refresh event-driven via each IP's `on_irq_change` callback bound to
  `AutoVSocCosimTop::update_irqs()` (using `SC_MANY_WRITERS` signals because MMIO, reset
  and worker contexts all publish updates).
- START/COMMAND clears operation status/busy but never clears latched `IRQ_STATUS`
  (W1C/reset only). BootCtrl is the exception (clears its own IRQ status at start).

## 5. ABI preservation

Device IDs 1..6/20/90/500, MMIO bases/sizes, HSM/ISP/LDC register offsets and access
semantics, HSM command IDs 1..7 / results 0..6 / capability bits, IRQ wires 0..7 and DMA
routing keys 0/2/3 are unchanged. See `../register-maps/*.md` and `../verification/final-report.md`.

## 6. Test binaries

- `build/test_common` — bridge validation/LE/delay, DMA channel, IRQ, reset controller,
  generation, device map, master registry, trace, config.
- `build/test_isp` — golden vectors, invalid configs, DMA failures, IRQ latch retention,
  timed BUSY/completion, reset during job, stages.
- `build/test_ldc` — golden identity/radial, interpolation/coordinate units, bounds,
  DMA failures, IRQ, timed, reset.
- `build/test_sip` — command KATs/failures, DMA failures, IRQ, reset/zeroization, busy
  rejection, `hmac_boot` serialization, trace no-key-bytes, timed completion.
- `build/test_secure` — existing secure KATs/BootCtrl/TRNG/SecDebug tests plus OTP
  failure/digest-clear and bridge checks.
