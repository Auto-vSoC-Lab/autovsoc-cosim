# Auto-vSoC v1 — SystemC TLM Co-simulation Backend (`autovsoc-cosim`)

Host-side SystemC TLM backend for the **Auto-vSoC v1** QEMU machine (`autovsoc-v1`).
It is a single common co-simulation process, connected to QEMU over a Unix-domain
socket using the legacy remote-port v4.x busaccess layout. It is **not** an on-chip
hardware block: QEMU exposes MMIO proxy windows for the logical IPs and forwards
interrupt wires/reset controls across the host bridge.

Source QEMU machine: <https://github.com/Auto-vSoC-Lab/qemu> (branch `master`,
machine `autovsoc-v1`).

## Components

| dev id | SystemC module | QEMU window / role |
|---|---|---|
| 1 | `HsmModule` (SHA-256, HMAC-SHA256, AES-CTR, AES-CMAC, ECDSA P-256, KeyVault = 16 slots) | `0x2400_0000` |
| 2 | `TrngModule` (deterministic seeded test mode) | `0x2420_0000` |
| 3 | `SecdebugModule` (lifecycle OPEN/PROVISIONED/LOCKED/RMA) | `0x2430_0000` |
| 4 | `BootctrlModule` (+ `RemoteOtp` using QEMU OTP) | `0x1000_8000` |
| 5 | `IspModule` (pass-through / RGB888 -> ARGB8888) | `0x2210_0000` |
| 6 | `LdcModule` (no-radial-distortion normalized mapping / radial bilinear correction) | `0x2220_0000` |
| 20 | `RemoteMemory` guest-memory initiator | DRAM / SRAM / OTP via QEMU |
| 90 | `CtrlBridge` reset target | reset target module id 1..6 |
| 500 | `remoteport_tlm_wires` | 8 IRQ wires: HSM done/err/alert, TRNG, secdebug, bootctrl, ISP, LDC |

OTP/eFuse remains a QEMU device. HSM and bootctrl access guest memory (and bootctrl
reaches QEMU OTP through `RemoteOtp`) with `RemoteMemory` `master_id=0`; ISP/LDC use
`MasterSecureMemory` with `master_id=2/3` so QEMU routes their frame-buffer accesses
through the `autovsoc-dma-fabric` master AddressSpaces.

The secure modules use OpenSSL for cryptographic primitives (SHA-256, HMAC, AES-CTR,
AES-CMAC, ECDSA P-256 verification, RNG). The OpenSSL EC backend is mandatory in
this build (`CryptoEngine::ecdsa_supported()` returns `true`), so ECDSA P-256
capability bit 5 is always advertised. `TrngModule`'s deterministic mode is a
non-production test mode.

## Repository layout

```text
include/
  common/          reusable IP helpers (job state/generation, timing, registers,
                   IRQ controller, DMA channel, master registry, trace, secure_mem)
  infrastructure/  SocConfig, clock-domain config, ResetController, DeviceMap
  devices/         separate devices: TRNG, SecDebug, BootCtrl
  ips/             ISP, LDC and SIP subsystems; sip/engines/ crypto backends
  legacy/          thin compatibility wrappers for moved header names
                   (build adds -Iinclude/legacy)
src/
  common/ infrastructure/ devices/ ips/   implementations of the above
  bridge_tlm.h     QEMU/Remote-Port adapter (RegTlmBridge, CtrlBridge,
                   RemoteMemory, MasterSecureMemory, RemoteOtp)
  cosim_top.cpp    composition/binding only
tests/
  common/test_common.cpp   bridge/DMA/IRQ/reset/trace/config tests
  isp/test_isp.cpp         ISP golden/error/BUSY/reset/timed tests
  ldc/test_ldc.cpp         LDC golden/interpolation/error/BUSY/reset/timed tests
  sip/test_sip.cpp         SIP commands/busy/IRQ/reset/trace/timed tests
  test_secure.cpp          secure KATs + boot/OTP/bridge checks
  vectors/                 Phase 0 golden ISP/LDC vectors
docs/           documentation index (see docs/README.md)
third_party/    libsystemctlm-soc submodule (libremote-port)
Makefile
```

Documentation index and precedence: [`docs/README.md`](docs/README.md). Normative QEMU-visible
register/ABI maps are in `docs/register-maps/`; internal IP specifications are in `docs/ip-specs/`;
baseline evidence and traceability are in `docs/verification/`.

### Legacy include paths (migration)

Flat `include/*.h` headers were moved into `include/common/`, `include/devices/`, and
`include/ips/**`. Thin compatibility wrappers with the old file names remain in
`include/legacy/`; the Makefile adds `-Iinclude/legacy` so existing `#include "hsm_module.h"`,
`#include "isp_module.h"`, `#include "ldc_module.h"`, `#include "key_vault.h"`,
`#include "secure_mem.h"`, `#include "crypto_engine.h"`, `#include "sha_engine.h"`,
`#include "aes_engine.h"`, `#include "ecdsa_engine.h"`, `#include "engine_result.h"`,
`#include "trng_module.h"`, `#include "secdebug_module.h"` and `#include "bootctrl_module.h"`
still compile. New code must include the canonical paths:

| Old name | Canonical path |
|---|---|
| `hsm_module.h` | `ips/sip/sip_ip.h` |
| `isp_module.h` / `ldc_module.h` | `ips/isp/isp_ip.h` / `ips/ldc/ldc_ip.h` |
| `key_vault.h` | `ips/sip/key_vault.h` |
| `secure_mem.h` | `common/secure_mem.h` |
| `crypto_engine.h`, `sha_engine.h`, `aes_engine.h`, `ecdsa_engine.h`, `engine_result.h` | `ips/sip/engines/...` |
| `trng_module.h`, `secdebug_module.h`, `bootctrl_module.h` | `devices/...` |

External builds that include the legacy names must add `-Iinclude/legacy`; the wrappers are
compatibility shims only and contain no implementation.

## Requirements

- C++17 compiler (`g++`), `make`
- SystemC 2.3.4 development headers/library
- OpenSSL development headers/library (`libssl`, `libcrypto`)
- `pthread`
- `libsystemctlm-soc` checked out at `third_party/libsystemctlm-soc`
  (pinned as a git submodule)

On Debian/Ubuntu/WSL, install the compiler/OpenSSL packages matching your distro
(for example `g++ make libssl-dev`), and install SystemC 2.3.4 development files
(`libsystemc-dev` or a local SystemC build). Override include/library paths via
`CXXFLAGS` / `LDLIBS` if SystemC is in a non-system prefix.

## Build

```bash
git clone https://github.com/Auto-vSoC-Lab/autovsoc-cosim.git
cd autovsoc-cosim
git submodule update --init --depth 1 third_party/libsystemctlm-soc

make -j4
# binary: build/autovsoc-cosim

# standalone unit/IP tests:
make test
# runs build/test_common, build/test_secure, build/test_isp,
#      build/test_ldc, build/test_sip
```

Overrides:

```bash
make -j4 BUILD=/tmp/autovsoc-cosim-build
make -j4 LIBSC=/path/to/libsystemctlm-soc
```

There are no hard-coded `/home/...` paths; build output defaults to `./build`.

## Run with QEMU

Start QEMU first so the Unix socket exists, then start the SystemC peer:

```bash
SOCK=/tmp/autovsoc-rport.sock

qemu-system-aarch64 -M autovsoc-v1 \
  -machine rport-socket=$SOCK -nographic &
./build/autovsoc-cosim "$SOCK"
```

If `rport-socket` is omitted, QEMU uses `/tmp/autovsoc-rport-<qemu-pid>.sock`.
The first access to a proxied window blocks QEMU until this process connects.
One SystemC client is accepted per QEMU run.

For QEMU QTests that exercise secure/video paths, point `AUTOVSOC_SC_BIN` at the
binary:

```bash
QTEST_QEMU_BINARY=/path/to/qemu-system-aarch64 \
AUTOVSOC_SC_BIN=$PWD/build/autovsoc-cosim \
/path/to/autovsoc-v1-test
```

(QEMU's QTest harness auto-spawns `autovsoc-cosim` for the tests that need a
SystemC-backed window.)

## Protocol / behaviour notes

- The bundled Remote-Port library includes optional capability/extended-layout support, but
  the current QEMU peer advertises no capabilities in HELLO and negotiates the legacy
  remote-port v4.x busaccess layout (58-byte packet: 20-byte header + 38-byte body). This
  bridge intentionally does not claim or depend on extended byte-enable, ATS/PASID,
  extended-attribute, or generalized master-ID semantics.
- `master_id` 0/2/3 is a QEMU routing key (generic/system memory 0, ISP 2, LDC 3), not a
  generic SMMU StreamID. In current QEMU, ISP/LDC master AddressSpaces sit behind the SMMUv3
  platform masters (fixed StreamID = fabric master id when translation is active); master 0
  goes directly to system memory.
- Reset notifications are sent by QEMU on dev 90; notifications before the first
  client connection are dropped (QEMU never blocks during realize/reset).
- `CtrlBridge` resets the targeted module and updates IRQ wires through
  `update_irqs()`.
- `BootctrlModule` preserves OTP fuses/rollback counters and lifecycle state in
  QEMU OTP/secdebug; its own image configuration/result is cleared by reset.
- Simulation profiles: `AUTOVSOC_PROFILE=functional` (default; command/START
  completion, status/result, output and IRQ are visible to the next MMIO read) or
  `AUTOVSOC_PROFILE=timed` (opt-in; BUSY observable, modeled stage/DMA delays,
  event-driven IRQ callbacks). `AUTOVSOC_TRACE=<non-empty>` enables structured
  trace events to stderr (never key bytes or payload dumps).
- Model resource limits (simulation constraints, not hardware ABI limits; environment
  values are validated and clamped to hard maxima):
  `AUTOVSOC_ISP_MAX_DIM`, `AUTOVSOC_ISP_MAX_STRIDE`, `AUTOVSOC_ISP_MAX_FRAME_BYTES`,
  `AUTOVSOC_ISP_MAX_PIXELS`, `AUTOVSOC_LDC_MAX_DIM`, `AUTOVSOC_LDC_MAX_STRIDE`,
  `AUTOVSOC_LDC_MAX_FRAME_BYTES`, `AUTOVSOC_SIP_MAX_BUF`, `AUTOVSOC_DMA_CHUNK`.
- No cycle-accurate timing, silicon-security, or cryptographic side-channel claims.

## Limitations

- Current QEMU peer uses the legacy remote-port layout (no `CAP_BUSACCESS_EXT_BASE`, byte
  enables, or ATS); the library itself supports optional extensions but this bridge does not
  rely on them.
- BootCtrl/`RemoteOtp` OTP transport failures map to `BAD_ARG (5)` (see `docs/register-maps/bootctrl.md`).
- Single SystemC client per QEMU run; first proxied access blocks for the client.
- `TrngModule` deterministic mode is for tests, not production entropy.
- OTP/eFuse is owned by QEMU, not this repository.
- All timing parameters are simulation-model estimates (`TBD` for real hardware).
- See [`docs/architecture/limitations.md`](docs/architecture/limitations.md) for the full list.
