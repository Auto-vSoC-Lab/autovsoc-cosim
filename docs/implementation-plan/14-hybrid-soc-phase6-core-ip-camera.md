# Hybrid SoC Phase 6 — Core IP and camera integration

Status: implemented/verified reduced test-only model (2027-01-01; `build/test_camera_pipeline`,
`docs/ip-specs/camera-subsystem.md`; QEMU CSI owner unchanged, SystemC camera hardware-local/test-only)
Depends on: Phase 2/3/4/5 and Phase 5.5 gate (`21-hybrid-soc-phase5.5-bootable-slice.md`); Phase 1 address map;
existing ISP/LDC/SIP implementation
Spec: spec §8.1, §8.4, §16 Phase 6, §14.4/14.6

## Goal

Add the camera front-end (sensor/deserializer/CSI-RX/camera controller) plus video SRAM/buffer allocator for a
deterministic CSI→ISP→LDC pipeline. ISP/LDC/SIP are already migrated to the common fabric in Phase 3; Phase 6
only consumes them and extends their data formats where scoped below.

## Review corrections (plan review 2026-12-31)

- **No duplicate migration ownership:** ISP/LDC/SIP fabric migration and removal of their per-IP DMA
  `dma_delay()` happen in Phase 3 (`11-hybrid-soc-phase3-dma-fabric.md`) and are complete before the Phase 5.5
  gate. Phase 6 must not re-migrate them or duplicate timing; it only adds camera/video integration and, if
  required, format extensions with new tests (golden/KAT/legacy ABI unchanged).
- **Generic proxy/IRQ integration contract:** new SystemC camera/CSI devices use the Phase 1 manifest-driven
  proxy descriptor, device-ID allocation namespace, IRQ aggregator/wire contract, and SystemC→QEMU control
  client (`20-hybrid-soc-integration-contracts.md` §1). No ad-hoc QEMU proxy registration; no new IRQ wire is
  claimed until the QEMU endpoint is implemented and qtests prove it. SystemC-only camera blocks remain
  hardware-local/test-only until owner/proxy mapping is approved.
- **QEMU CSI owner migration:** QEMU currently owns `autovsoc-csi` at `0x2200_0000`; before SystemC CSI-RX is
  QEMU-visible, remove/disable the QEMU owner in a coordinated QEMU-fork patch with updated qtests, or keep
  SystemC camera at a distinct non-conflicting test aperture explicitly labelled test-only. OTP/DPU/GIC
  ownership remains unchanged unless separately migrated. Record the selected owner in the ownership matrix
  and `docs/architecture/dma-routing-ownership.md`/`memory-ownership.md` as applicable.
- **RAW12 scope boundary:** existing ISP is RGB888-only. Phase 6 adds RAW12 handling only as an explicit,
  bounded, specified feature (pack/parse/format conversion contract and tests) or rejects RAW12 with explicit
  `UNSUPPORTED`; do not claim BLS/DPC/LSC/demosaic/CCM/AE/AWB or full ISP pipeline. Sensor/CSI frame format
  capabilities are recorded in the IP spec/capability manifest.
- **Phase 5.5 gate:** Phase 6 starts only after the real-QEMU bootable slice passes; if camera needs new
  QEMU-visible endpoints, those follow the integration contract and are validated by qtest first.

## Ownership migration gate

- Current QEMU owns `autovsoc-csi` (`0x2200_0000`) and `autovsoc-dpu` (`0x2300_0000`), and OTP
  (`0x2410_0000`); SystemC owns HSM/SIP, TRNG, SecDebug, BootCtrl, ISP, LDC.
- Before enabling a SystemC model at an address owned by QEMU, the QEMU owner must be removed/disabled in a
  coordinated QEMU patch + qtests, or the SystemC model must be validated at a non-conflicting test aperture.
  No two implementations may own the same device/window/state.
- Existing HSM/SIP/ISP/LDC ABI/register map/Functional behavior remains frozen; migration is internal
  (`DmaInitiator`/fabric timing) not ABI.

## Scope

- ISP/LDC/SIP: already on the common fabric from Phase 3; Phase 6 verifies them through the Phase 5.5 slice and
  CSI→ISP→LDC pipeline without changing ABI/golden/KAT or double-counting timing. Any format extension (e.g.
  bounded RAW12) requires an explicit spec section and new tests; unsupported formats return explicit errors.
- BootCtrl/OTP/TRNG/Secure Debug: remain on existing adapters/interfaces; OTP remains QEMU-owned until an
  approved SystemC OTP migration (explicit owner record). Keep BootCtrl secure-boot flow passing.
- Camera front-end (reduced): 2 camera inputs (up to 4 configurable), 2 CSI virtual channels (up to 4),
  RAW12 input, RGB888/YUV output where supported; frame source = synthetic generator or deterministic file replay;
  sensor register model; camera I2C; deserializer/C-PHY protocol-level abstraction; CSI-RX packet/frame assembly,
  VC/data type selection, frame start/end/line counters, packet/error/overflow/link-loss events, DMA destination/
  stride/format, IRQ status/enable/W1C, reset/link reinit.
- Video SRAM: bounded 1 MiB pool/buffer allocator with ownership/capacity/arbitration checks; no unbounded
  allocation; deterministic frame IDs; queue full explicit drop/overflow event (no silent overwrite).
- Reduced default frame 1280×720@30 (`MODEL DEFAULT`); extended 1920×1080 test optional; FAST profile may use
  smaller frames with identical register/DMA semantics.

## Files

**Add:**
```text
include/ips/video/csi_rx.h            src/ips/video/csi_rx.cpp
include/ips/video/camera_ctrl.h       src/ips/video/camera_ctrl.cpp
include/ips/video/deserializer.h      src/ips/video/deserializer.cpp
include/ips/video/i2c_camera.h        src/ips/video/i2c_camera.cpp
include/memory/video_sram.h           src/memory/video_sram.cpp
tests/video/test_camera_pipeline.cpp
docs/ip-specs/csi_rx.md (or camera-subsystem.md)
```

**Modify:** `include/platform/autovsoc_top.*` (composition/config for camera/video SRAM; Phase 1 manifest/proxy
entries), `soc_address_map` (new non-conflicting regions with ownership/access policy), Makefile/tests,
docs/register-maps + requirements-to-tests. Do not modify Phase 3 fabric migration of ISP/LDC/SIP. Coordinate any
QEMU CSI/OTP owner removal as separate QEMU-fork change, not inside cosim patch.

## Tasks

1. Verify Phase 3 ISP/LDC/SIP fabric integration still matches golden/KAT and no double timing after Phase 5.5.
2. Integrate camera/CSI devices through the Phase 1 manifest proxy/IRQ/control contracts; keep QEMU-owned
   OTP/DPU/GIC ownership unchanged; document selected QEMU CSI owner transition.
3. Implement camera sensor/replay/deserializer/CSI-RX/camera controller/I2C with bounded frame queues and
   event/IRQ/status programming interface.
4. Implement video SRAM pool/buffer allocator and frame ID propagation.
5. Wire CSI→ISP→LDC deterministic dataflow; golden end-to-end test; error/overflow/reset tests; RAW12 boundary
   either implemented per explicit spec or rejected with `UNSUPPORTED`.
6. Resolve QEMU CSI owner transition (coordinated patch + qtest) or keep SystemC CSI test-only/gated at a
   non-conflicting aperture.

## Tests

- Existing ISP/LDC/SIP golden/KAT tests unchanged; 5 standalone binaries + QEMU 37/37 pass.
- Camera: sensor config, frame reception from replay, 2 streams without buffer corruption, packet error/overflow,
  link loss, stop/reset, frame ID trace.
- CSI→ISP→LDC golden output deterministic; DMA/IRQ/status visible through driver-style MMIO sequence (no direct
  C++ calls in integration test).
- Video SRAM capacity/overflow returns explicit error; no silent overwrite.
- Reset cancels future writes; already committed rows/bursts remain; no stale IRQ.

## Acceptance gate

- CSI/ISP/LDC camera pipeline golden test passes; legacy ABI regression passes; no duplicate owner at any
  address/device; QEMU qtests pass.
- Phase 6 docs/register-maps update; Phase 8 entry: video output/frames available for display/NPU consumers.

## Risks / TBDs

- QEMU already owns CSI/OTP; ownership migration requires coordinated QEMU changes and qtest updates; until then
  SystemC camera integration may be test-only/gated, not QEMU-visible.
- Phase 3 migration is a hard prerequisite; do not duplicate ISP/LDC/SIP migration or per-IP `dma_delay()`
  removal in Phase 6.
- RAW12/ISP RAW processing vs existing ISP RGB888-only model: new format handling must be explicitly specified
  and tested; do not claim full ISP pipeline (BLS/DPC/LSC/demosaic/CCM/AE/AWB not in scope unless separately
  approved).
- Frame buffer memory can be large; enforce configured bounds and deterministic reduced defaults.
