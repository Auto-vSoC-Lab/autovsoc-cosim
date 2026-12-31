# Hybrid SoC Phase 5.5 — Bootable Hybrid Vertical Slice (must-pass)

Status: planned (gated; mandatory integration milestone after Phase 5, before Phase 6+)
Depends on: Phase 0–5 accepted and green (QEMU rebuild, config/address map/registries, MemoryService, DmaFabric,
SystemMmu/firewall, DRAM controller); `20-hybrid-soc-integration-contracts.md`
Controlling spec: §2.5, §2.6, §14.5, §16, §21 Sprint E

## Goal

Prove the QEMU + SystemC hybrid architecture works with **actual QEMU software execution**, before expanding to
camera/NPU/display/SAIL/SCP/HSIO. This is not a direct SystemC C++ unit test.

## Required end-to-end flow

```text
QEMU APP CPU (2x cortex-a720ae, firmware)
   -> MMIO via Remote-Port proxy
   -> SystemC ISP / LDC / SIP register targets
   -> SystemC job execution + DMA through DmaFabric/SystemMmu/DRAM controller
   -> QemuRamBackend -> Remote-Port dev20 -> QEMU guest RAM
   -> systemC IRQ -> QEMU IRQ route -> QEMU CPU/GIC observes IRQ
   -> CPU reads DMA output from guest RAM and verifies expected bytes
   -> reset/cancellation path tested (no stale completion/IRQ/output)
```

## Scope

- Firmware image (bare-metal AArch64, deterministic) runs on 2 APP CPUs; performs driver-style MMIO sequence
  (no direct C++ helper calls) for at least one existing IP (ISP and/or LDC; SIP SHA-256/AES optional in same
  slice) and waits/polls or receives IRQ.
- SystemC ISP/LDC/SIP connected through the shared SystemC DmaFabric/SystemMmu/DRAM timing path from Phase 3–5;
  migration path must use the approved pre-translated/direct QEMU route (no double QEMU fabric/SMMU
  arbitration/translation; see contract §4).
- QEMU guest RAM is QEMU-backed (`QemuRamBackend`); CPU direct RAM bypass remains explicitly reported in the
  effective config/run manifest (`qemu_direct`), not hidden.
- IRQ path: SystemC IP completion/error reaches the intended QEMU CPU through the approved IRQ route; legacy
  8-wire mapping still works; any new IRQ aggregator/wires device from the integration contract is tested if
  used.
- Reset/cancellation: reset an IP (QEMU reset domain / dev 90 or SystemC→QEMU control if implemented) during
  active timed job; verify no stale IRQ/completion/output and no QEMU hang.
- Run manifest records: QEMU commit/binary version, SystemC/GCC version, profile, CPU memory mode
  (`qemu_direct`), enabled SLICE devices, known bypasses, test commands/results.

## Acceptance tests

1. `qtest`/firmware boot: 2× APP CPUs boot firmware and access a SystemC IP MMIO proxy; guest reads version /
   writes registers / observes status.
2. Firmware starts ISP (and/or LDC/SIP) job; SystemC DMA reads/writes QEMU guest RAM through approved route;
   CPU reads expected output bytes from guest RAM and checks golden digest/pixels.
3. IRQ delivery: SystemC IP asserts completion/error IRQ; QEMU CPU/GIC receives it; guest handler clears/W1C
   and verifies no duplicate/stale IRQ.
4. Timed/fabric path: deterministic busy/status and output commit ordering; `qemu_direct` CPU bypass reported;
   no double timing (only one fabric/SMMU/DRAM controller accounts latency).
5. Reset/cancellation: reset during active job yields `RESET_CANCELLED`/no stale completion/IRQ; committed bytes
   remain per policy; QEMU continues running.
6. Run twice (repeatability): identical golden output and deterministic config/manifest; full legacy 5 test
   binaries and QEMU 37/37 still pass.

## Files / deliverables

**Add:**
```text
firmware/hybrid_slice/                  # bare-metal AArch64 slice firmware + build script/README
tests/e2e/test_hybrid_slice.py|sh       # QEMU qtest/firmware harness invocation
docs/verification/phase5.5-report.md    # commands, exit codes, outputs, run manifest, bypass disclosure
configs/compact.json (update slice settings)
```

**Modify:** QEMU-side qtest harness (coordinated QEMU fork patch if new proxy/IRQ/control endpoints are used);
`docs/architecture/limitations.md`, `docs/verification/requirements-to-tests.md`; update plan statuses.

## Acceptance gate

- Real QEMU guest firmware (not C++ unit test) configures an IP through MMIO, observes IRQ, DMA writes guest
  RAM, and CPU verifies expected bytes; reset/cancellation passes; run manifest contains QEMU/SystemC versions,
  `qemu_direct` bypass and exact results.
- No double arbitration/timing/translation; ownership matrix matches actual transaction path.
- Existing legacy tests and QEMU 37/37 remain green.
- If gate fails, do not start Phase 6–10 IP expansion; fix contracts/routing first.

## Risks / TBDs

- Requires approved QEMU proxy/IRQ/control contract changes (new devices/wires or wiring) and QEMU rebuild;
  until QEMU changes are approved, slice is blocked and no guest-visible new IP claim may be made.
- Time sync must follow Phase 0 `qemu-systemc-time-sync.md` policy; no synchronized CPU/SystemC timestamp
  claim before evidence.
- Firmware is bare-metal reduced deterministic slice, not Linux/driver completeness; Linux boot remains future
  acceptance for full platform.
