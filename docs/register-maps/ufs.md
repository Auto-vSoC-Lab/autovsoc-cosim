# UFS register/interface map (Phase 10, hardware-local/test-only)

QEMU has no UFS owner; test aperture `hsio_sc` is unmapped. Model (`Ufs`):
one host controller + memory-backed storage image (default 64 KiB known
deterministic image), queue depth 4 default; M-PHY link state
OFF/ACTIVE/HIBERNATED; commands READ/WRITE/FLUSH/QUERY/RESET with offset/length
bounds and explicit TARGET_ERROR; ERROR_INJECT target fault; timeout injection
(`TIMEOUT`); EXTENDED_ABORT explicit `UNSUPPORTED`; queue-full explicit;
controller reset clears queue/state while storage image persists; counters
completed/bytes. Master 11 / StreamID 0x0a0 reserved in registry (no hardware
DMA path needed in the memory-backed model).
