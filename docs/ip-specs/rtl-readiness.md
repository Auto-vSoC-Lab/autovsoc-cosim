# RTL-readiness gap checklist

Status: analysis (2026-12-31); not an RTL specification
Scope: answers "are the current IP specs enough to build **production synthesizable RTL**?"
Answer: **No.** The specs are a SystemC functional co-simulation model (host-side, OpenSSL-backed,
Remote-Port transport). They are a good **contract seed** for RTL (register ABI, algorithms, golden data,
IRQ/reset semantics) but deliberately lack the microarchitecture / bus / timing / verification layer that
production RTL requires. This file is the checklist of what transfers and what must be added per IP.
Companion: `docs/limitations` (planned Phase 5) will record the open items; this file records the gaps now.

## How to read this

- **Transfers as-is** — reuse 1:1 in RTL (frozen ABI + exact behavior + reference data).
- **Seed / parameterize** — correct in spirit but must be turned into concrete microarchitecture values.
- **Missing (blocker)** — not in any current spec; must be designed before RTL sign-off.

## What transfers as-is (all IPs)

- `../register-maps/{hsm,isp,ldc,trng,secdebug,bootctrl,remote-port}.md` — offsets, reset values,
  access policy (RO/WO/RW/W1C), readback, reserved-read-0/write-ignore. This is the RTL register-file spec.
- Command/result/capability codes — HSM commands 1..7, results 0..6, capability bits 0..5; BootCtrl results
  0..5. Frozen; reuse verbatim.
- Exact algorithms/formulas — ISP RGB888→ARGB8888 byte map; LDC coordinate + bilinear + Q16.16 K1/K2;
  crypto KATs and key layouts (AES-CTR IV at `src+len`, CMAC zero-length, ECDSA `X||Y` + `hash32||sig64`).
- Golden vectors — `tests/vectors/*.bin` become RTL testbench reference data (byte-for-byte).
- IRQ semantics — level = `(IRQ_STATUS & IRQ_ENABLE) != 0`, W1C clear, latch retention (START clears STATUS
  not IRQ_STATUS), BootCtrl exception.
- Reset-domain gating — SCP vs SECURE reset behavior (SecDebug/BootCtrl OTP persistence).

## Per-IP RTL readiness

| IP | dev | Transfers as-is | Seed (needs concreting) | Blocker (missing) |
|---|---:|---|---|---|
| ISP | 5 | register map, convert map, kMaxDim=256, vectors, IRQ | `max_stride` model limit, functional-completion mechanism | pipeline/cycle timing, bus (no AXI), DMA engine, resource budget |
| LDC | 6 | register map, coordinate+bilinear math, Q16.16, vectors, IRQ | `ldc_max_frame_bytes=1MiB` (sets RAM size), `max_stride` | same as ISP + interpolation datapath area/latency |
| SIP/HSM | 1 | register map, commands/results/caps, key layouts, KATs, IRQ | `hmac_boot` busy/reset serialization; Key Vault zeroize policy | crypto **cores** (SHA/AES/CMAC/ECDSA in HW, not OpenSSL), timing, bus, DMA |
| TRNG | 2 | register map, deterministic seed, STATUS power-on/reset `0x2` | deterministic xorshift64 (test-only) | production entropy source + health tests, bus |
| SecDebug | 3 | register map, lifecycle 0..3, STATUS bits, reset no-op, persistence | — | bus; debug-port/trace wiring (out of scope) |
| BootCtrl | 4 | register map, results 0..5, OTP word14/15 semantics, OTP failure→BAD_ARG, digest clear-on-start | OTP failure path timing/side effects | bus, DMA, HMAC core (shares SIP), OTP failure path |

## Cross-cutting gaps (the layer the specs intentionally skip)

1. **Cycle timing / pipeline** — specs use "simulation estimates / TBD"
   (`T_job = T_setup + T_dma_read + T_processing + T_dma_write + T_completion`). RTL needs fixed pipeline
   depth, per-operation cycle latency, and the cycle at which STATUS/IRQ update. Not present.
2. **Bus protocol** — only `SecureMemory::read/write(bool)` exists. No AXI4/AXI-Lite/AHB/APB, no handshake,
   burst, ordering, or backpressure. The QEMU Remote-Port bridge is the host interface, **not** the on-chip bus.
3. **Clock & CDC** — `clock_domains.h` is a config struct with period `TBD`. No synchronizers, CDC analysis,
   clock gating, multi-domain pipeline.
4. **Reset tree** — "active-high reset" + reset-domain gating documented, but no async/sync reset, reset
   ordering, per-domain reset assertion/withdrawal in RTL.
5. **DMA engine** — `DmaChannel` 4096-byte chunking + "no rollback" is a software model. RTL needs FIFOs,
   descriptors, channel arbitration, error/timeout, and the master-ID routing (0/2/3) as on-chip masters.
6. **Resource budget** — no BRAM/DSR/area, bit widths, FIFO depths. `ldc_max_frame_bytes=1MiB` is a
   RAM-sizing decision, not yet specified as on-chip memory.
7. **Crypto core** — SHA-256/HMAC/AES-CTR/AES-CMAC/ECDSA are OpenSSL (host software). RTL must select HW
   crypto cores. The specs explicitly disclaim silicon-security and side-channel behavior — that part does **not**
   transfer; security must be re-engineered and separately certified.
8. **RTL verification** — current coverage is host tests + QEMU qtests + golden vectors. Missing: RTL
   testbench, UVM testbench/sequence library, SVA / formal properties, functional + reset + coverage sign-off.

## Production-RTL sign-off criteria (per IP)

- [ ] Register file generated/verified against `../register-maps/<ip>.md` (1:1 offsets, reset, access).
- [ ] Cycle-accurate pipeline with defined STATUS/IRQ update cycle.
- [ ] On-chip bus interface (AXI/AHB/APB) with handshake + error signals defined.
- [ ] Clock plan + CDC for every domain crossing; reset tree defined.
- [ ] DMA as real engine (FIFO/descriptor/arbitration), not chunked software model.
- [ ] On-chip resource budget (BRAM/area/FIFO) sized and documented.
- [ ] Crypto IP: HW cores selected + security/side-channel assessment (new, not carried over).
- [ ] RTL testbench + UVM + SVA/formal + coverage report; golden vectors as reference.
- [ ] Reset-domain gating matches `secdebug`/`bootctrl` qtest expectations.

## Skipped / limits

- This is a gap checklist, not an RTL design; no RTL artifacts are defined here.
- Not verified against a bus spec (none exists in the repo); "bus" is stated generically (AXI/AHB/APB).
- Security/side-channel readiness is out of scope of the current functional specs by their own non-goals.
