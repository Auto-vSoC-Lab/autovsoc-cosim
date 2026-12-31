# Hybrid SoC Phase 6 — Core IP and camera integration

Status: planned (gated; not authorized until Phase 3/4/5 accepted for shared DMA/memory/SMMU path)
Depends on: Phase 2/3/4/5; Phase 1 address map; existing ISP/LDC/SIP implementation
Spec: spec §8.1, §8.4, §16 Phase 6, §14.4/14.6

## Goal

Migrate existing Auto-vSoC core IPs onto shared DMA/fabric, preserve legacy ABI/behavior, and add the camera
front-end (sensor/deserializer/CSI-RX/camera controller) plus video SRAM/buffer allocator for a deterministic
CSI→ISP→LDC pipeline.

## Ownership migration gate

- Current QEMU owns `autovsoc-csi` (`0x2200_0000`) and `autovsoc-dpu` (`0x2300_0000`), and OTP
  (`0x2410_0000`); SystemC owns HSM/SIP, TRNG, SecDebug, BootCtrl, ISP, LDC.
- Before enabling a SystemC model at an address owned by QEMU, the QEMU owner must be removed/disabled in a
  coordinated QEMU patch + qtests, or the SystemC model must be validated at a non-conflicting test aperture.
  No two implementations may own the same device/window/state.
- Existing HSM/SIP/ISP/LDC ABI/register map/Functional behavior remains frozen; migration is internal
  (`DmaInitiator`/fabric timing) not ABI.

## Scope

- ISP/LDC: connect to common fabric (`DmaInitiator`), remove per-IP `dma_delay()` when fabric owns DMA timing;
  keep processing timing and Functional fast path; preserve golden vectors, reset/IRQ semantics and QEMU qtests.
- SIP/HSM: preserve Key Vault, commands/results/caps, `hmac_boot` serialization; use fabric/legacy adapter per
  Phase 3 migration order; ensure no double timing and no key/plaintext trace.
- BootCtrl/OTP/TRNG/Secure Debug: integrate through existing adapters/interfaces; OTP remains QEMU-owned until
  an approved SystemC OTP migration (explicit owner record). Keep BootCtrl secure-boot flow passing.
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

**Modify:** `include/ips/{isp,ldc,sip}` DMA integration (adapter/fabric), `include/platform/autovsoc_top.*`
(composition/config for camera/video SRAM), `soc_address_map` (new regions, non-conflicting), Makefile/tests,
docs/register-maps + requirements-to-tests. Coordinate any QEMU CSI/OTP owner removal as separate QEMU-fork
change, not inside cosim patch.

## Tasks

1. Migrate ISP then LDC then SIP to `DmaInitiator`/fabric; verify golden/KAT outputs byte-identical and no
   double DMA timing; remove obsolete per-IP DMA delay only after fabric tests pass.
2. Integrate BootCtrl/OTP/TRNG/SecureDebug with single-owner table and existing ABI/tests.
3. Implement camera sensor/replay/deserializer/CSI-RX/camera controller/I2C with bounded frame queues and
   event/IRQ/status programming interface.
4. Implement video SRAM pool/buffer allocator and frame ID propagation.
5. Wire CSI→ISP→LDC deterministic dataflow; golden end-to-end test; error/overflow/reset tests.
6. Resolve QEMU CSI owner transition (coordinated patch) or keep QEMU CSI owner and gate SystemC CSI integration.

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
- RAW12/ISP RAW processing vs existing ISP RGB888-only model: new format handling must be explicitly specified
  and tested; do not claim full ISP pipeline (BLS/DPC/LSC/demosaic/CCM/AE/AWB not in scope unless separately
  approved).
- Frame buffer memory can be large; enforce configured bounds and deterministic reduced defaults.
