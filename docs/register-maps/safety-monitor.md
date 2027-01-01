# Safety Monitor register map (Phase 9, hardware-local/test-only)

Not a QEMU-visible ABI; test aperture `sail_sc`. API model (`SafetyMonitor`):
register source IDs with names; configure per-source severity/reaction policy
(LOG_ONLY/IRQ/ISOLATE_SUBSYSTEM/SUBSYSTEM_RESET/SAFE_STATE); report events with
source, severity, domain, time_ns and description; bounded 64-entry log with
overflow counter; fault latch persistence; IRQ latch for IRQ reaction; reaction
callback with event/domain/reaction; ack/clear; reset. Unknown sources/severity/
reaction return explicit errors. Time values come from the Phase 7 SystemC
timestamp authority (no host wall clock).
