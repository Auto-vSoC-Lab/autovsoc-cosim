# CAN/CAN-FD register/interface map (Phase 10, hardware-local/test-only)

QEMU remains owner of CANFD at `0x2010_0000`; test aperture `hsio_sc` unmapped.
Model (`CanBus`/`CanController`): abstract in-memory bus/peer, nominal/data bit
timing validation, classic (<=8 bytes) and FD (<=64 bytes) frames, standard
11-bit/extended 29-bit ID validation, RX acceptance filters (id/mask),
bounded RX queue with explicit overflow counter/error, TX/RX counters,
inject_tx_error counters and bus-off at TEC>=256, explicit BUS_OFF/NOT_ATTACHED/
BAD_CONFIG errors, bus-off recovery, reset. No analog waveform/bit-level
arbitration claim.
