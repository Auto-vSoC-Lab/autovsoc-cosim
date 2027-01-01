# autovsoc-cosim documentation index

Status: living index (introduced 2026-12-31 from Phase 0 / Opus review)
Authority: source code and QEMU `tests/qtest/autovsoc-v1-test.c` are ground truth; documents below record the
contracts and evidence. When a document conflicts with source, treat it as a bug and fix the document.

## Document precedence

1. **Normative external ABI** — `register-maps/` (device IDs, windows, offsets, access, reset, commands, results,
   capability bits, IRQ/status semantics, Remote-Port/DMA routing).
2. **Internal IP behavior** — `ip-specs/` (state machine, stages/engines, DMA/buffer model, timing profile,
   validation/error mapping, reset/IRQ, security, test/traceability plan). Each section is labelled
   **Current baseline**, **Target behavior**, or **Implemented evidence**.
3. **Cross-IP policy** — `architecture/` (layers, terminology, timing/reset contract, transport/DMA boundary,
   limitations). `architecture/current-state.md` is the baseline inventory snapshot.
4. **Evidence only** — `verification/` (executed commands/results, traceability matrix, final report). Do not put
   normative requirements here.
5. **Implementation plans** — `implementation-plan/` (Hybrid SoC plan set `07`–`21`, including integration
   contracts `20` and Phase 5.5 bootable-slice gate `21`; review branch `plan/hybrid-soc`).
6. External inputs outside this repository: `D:\Auto-vSoC-Lab\promts\` (task prompts + controlling specs) and
   `D:\Auto-vSoC-Lab\plans\` (working plan archive). They are reference/planning material, not the canonical
   evolving IP specification.

## Layout

```text
docs/
├── README.md                     this index
├── architecture/
│   ├── current-state.md          Phase 0 baseline inventory and known gaps
│   ├── terminology.md            shared definitions (profiles, limits, routing keys, latch retention)
│   ├── timing-and-reset.md       normative completion/IRQ/reset/timing contract
│   ├── overview.md               final architecture and current→target mapping (implemented)
│   ├── transport-and-dma.md      transport/DMA boundary details (implemented)
│   ├── cpu-backend-matrix.md     Phase 0 CPU models/features/gaps and rebuild evidence
│   ├── qemu-systemc-boundary.md  Phase 0 ownership/memory paths and QWP boundary
│   ├── ownership-matrix.md       Phase 0 current/target ownership and single-owner gates
│   ├── memory-ownership.md       Phase 0 memory accessibility/address-width/cache policy
│   ├── dma-routing-ownership.md  Phase 0 DMA/SMMU paths, pipeline and timing ownership
│   ├── system-control.md         Phase 7 clock/reset/power/PLL/MHU/IRQ/timestamp/DMAC
│   ├── qemu-systemc-time-sync.md Phase 0 time-sync prototype and async-worker gate failure
│   └── limitations.md            known limitations/TBDs (implemented)
├── ip-specs/
│   ├── template.md               required outline for every IP spec
│   ├── isp.md                    ISP internal specification
│   ├── ldc.md                    LDC internal specification
│   ├── sip.md                    SIP internal specification (external ABI = register-maps/hsm.md)
│   ├── trng.md                   TRNG (separate device)
│   ├── secdebug.md               SecDebug (separate device)
│   ├── bootctrl.md               BootCtrl (separate device; uses HSM ABI)
│   ├── camera-subsystem.md       Phase 6 camera/CSI/video SRAM test-only model
│   ├── npu.md                    Phase 8 reduced NPU model
│   ├── display-media.md          Phase 8 GPU/DPU/Codec/DSC/eDP/SLC reduced models
│   ├── sail.md                   Phase 9 DCLS/Safety Monitor/SAIL reduced model
│   ├── scp.md                    Phase 9 SCP/PVT reduced model
│   ├── hsio.md                  Phase 10 PCIe/UFS/Ethernet/CAN/PTP reduced models
│   ├── peripherals.md           Phase 10 I2C/SPI/GPIO/WDT/timer/pinmux/IO-DMAC
│   └── rtl-readiness.md          gap checklist: what transfers to RTL, what is missing, sign-off criteria
├── register-maps/                normative QEMU-visible ABI
│   ├── hsm.md  isp.md  ldc.md  trng.md  secdebug.md  bootctrl.md  remote-port.md
│   ├── npu.md  gpu.md  dpu.md  codec.md  dsc_edp.md  (Phase 8 test-only maps)
│   ├── dcls.md  safety-monitor.md  scp.md  (Phase 9 test-only maps)
│   ├── pcie.md  ufs.md  ethernet.md  can.md  ptp.md  peripherals.md  (Phase 10)
├── verification/
│   ├── baseline-report.md        Phase 0 executed evidence + provenance
│   ├── phase0-feasibility-report.md  Phase 0 rebuild/test evidence, conflicts, open gate
│   ├── phase1-platform-report.md     Phase 1 platform skeleton/test evidence and limits
│   ├── phase5.5-report.md            Phase 5.5 bootable slice + QWP-1/QWP-4 evidence
│   ├── hybrid-final-report.md        Phase 11 final verification report
│   ├── release-manifest.md           Phase 11 release manifest
│   ├── unsupported-features.md       Phase 11 unsupported/out-of-scope manifest
│   ├── traceability.md               Phase 11 traceability summary
│   ├── requirements-to-tests.md  traceability matrix (living)
│   └── final-report.md           Phase 5 engineering report (implemented)
├── implementation-plan/          Hybrid SoC plan set 07–21 (review branch)
└── legacy/                       archive only; create only if real superseded documents exist
```

## Conventions

- Lowercase kebab-case filenames; one stable document per concern; no version numbers in filenames.
- Each document starts with `Status`, `Date`, implementation files and QEMU references where applicable.
- `register-maps/hsm.md` keeps the external name **HSM** (QEMU ABI); `ip-specs/sip.md` describes the internal
  Security IP architecture and links to `hsm.md`.
- New limits introduced by the refactor are labelled **simulation-model resource limits**, not hardware ABI limits.
- Planned behavior must never be presented as current behavior; label sections explicitly.
