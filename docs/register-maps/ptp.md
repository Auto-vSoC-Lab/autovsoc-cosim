# PTP register/interface map (Phase 10, hardware-local/test-only)

`PtpClock` has no QEMU-visible ABI; test aperture `hsio_sc` unmapped. Uses only
Phase 7 `GlobalTimestamp` (SystemC simulation time; never host wall clock):
`capture_tx(frame_id)`/`capture_rx(frame_id)` return monotonic ns and associate
frame IDs; lookup tx/rx time; compare value/reached; reset. No hardware PTP
clock servo or packet timestamp correction claim.
