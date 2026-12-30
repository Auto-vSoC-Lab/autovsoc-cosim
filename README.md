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
| 6 | `LdcModule` (identity / radial bilinear correction) | `0x2220_0000` |
| 20 | `RemoteMemory` guest-memory initiator | DRAM / SRAM / OTP via QEMU |
| 90 | `CtrlBridge` reset target | reset target module id 1..6 |
| 500 | `remoteport_tlm_wires` | 8 IRQ wires: HSM done/err/alert, TRNG, secdebug, bootctrl, ISP, LDC |

OTP/eFuse remains a QEMU device. HSM and bootctrl access guest memory (and bootctrl
reaches QEMU OTP through `RemoteOtp`) with `RemoteMemory` `master_id=0`; ISP/LDC use
`MasterSecureMemory` with `master_id=2/3` so QEMU routes their frame-buffer accesses
through the `autovsoc-dma-fabric` master AddressSpaces.

The secure modules use OpenSSL for cryptographic primitives (SHA-256, HMAC, AES-CTR,
AES-CMAC, ECDSA P-256 verification, RNG). ECDSA P-256 is advertised only when the
linked OpenSSL supports it. `TrngModule`'s deterministic mode is a non-production
test mode.

## Repository layout

```text
include/        public module headers (secure + ISP/LDC)
src/            cosim_top.cpp, bridge_tlm.h, secure module implementations
tests/          test_secure.cpp standalone secure KAT testbench
third_party/    libsystemctlm-soc submodule (libremote-port)
Makefile
```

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
`CXXFLAGS` / `LDFLAGS` / `LDLIBS` if SystemC is in a non-system prefix.

## Build

```bash
git clone https://github.com/Auto-vSoC-Lab/autovsoc-cosim.git
cd autovsoc-cosim
git submodule update --init --depth 1 third_party/libsystemctlm-soc

make -j4
# binary: build/autovsoc-cosim

# standalone secure KAT testbench (all secure modules):
make test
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

- Implements legacy remote-port v4.x busaccess layout only (58-byte packet:
  20-byte header + 38-byte body); no extended caps, byte-enables, master-id
  extension, or ATS.
- Reset notifications are sent by QEMU on dev 90; notifications before the first
  client connection are dropped (QEMU never blocks during realize/reset).
- `CtrlBridge` resets the targeted module and updates IRQ wires through
  `update_irqs()`.
- `BootctrlModule` preserves OTP fuses/rollback counters and lifecycle state in
  QEMU OTP/secdebug; its own image configuration/result is cleared by reset.
- No cycle-accurate timing, silicon-security, or cryptographic side-channel claims.

## Limitations

- Legacy remote-port layout only; no `CAP_BUSACCESS_EXT_BASE`, byte enables, or ATS.
- Single SystemC client per QEMU run; first proxied access blocks for the client.
- `TrngModule` deterministic mode is for tests, not production entropy.
- OTP/eFuse is owned by QEMU, not this repository.
