# DRAM controller contract (Phase 5)

Status: behavioral DRAM timing front-end implemented (2027-01-01). No cycle-accurate/PHY/vendor model;
CPU traffic bypasses it in `qemu_direct`.

## Model

- `DramTimingConfig` (`include/memory/dram_timing.h`): MODEL DEFAULTS configurable: 1 controller, 1 channel,
  4 banks/channel, 128-bit bus, read 12 ns, write 10 ns, activate 14 ns, precharge 14 ns, row-active min
  32 ns, write recovery 12 ns, 8 GiB/s modeled, queue depth 16.
- `DramController` (`include/memory/dram_controller.h`): wraps a `MemoryTarget` backend (e.g.
  `QemuRamBackend`; `SparseMemory` in unit test) as a timing/front-end — **no second copy of DRAM bytes**.
  Address mapping derives channel/bank/row; per-bank open-row state classifies row miss/hit/conflict;
  service time includes activate/precharge/read-write command/write recovery/data burst time and row-active
  minimum. `service_time_ns` is returned once as target service time; fabric link timing remains separate
  (single owner). Backend errors propagate without fake success; `reset()` clears controller state/stats while
  backend DRAM bytes are preserved.
- Address range checks use subtraction-safe `memory_range_within`; backend/4 GiB capability remains enforced by
  `QemuRamBackend` (config/manifest validation rejects QEMU RAM >4 GiB).

## Timing ownership

DMA Fabric owns link/setup transfer (`fabric_link_bytes_per_second`, NoC bandwidth) and per-request burst
admission with the standalone WRR primitive (no concurrent multi-master queue contention modeled).
DramController owns ACT/PRE/RCD/RP, bank scheduling/queue, read/write turnaround and DRAM data burst
(`T_target_service_ns`); remote-port transport delay follows Phase 0 time-sync policy (not separately modeled).
No double count of DRAM bandwidth in the fabric term.

## Tests

`tests/memory/test_dram.cpp` (`build/test_dram`): row-miss vs row-hit timing difference, row-conflict
precharge+activate increase, data integrity and reset preserving backed bytes, address range rejection, and
backend error propagation (`BackendError`, zero completed bytes).

## Limitations

- Reduced address mapping uses fixed bit fields (bank `[13:12]`, channel `[15:14]`, row `[31:16]`) and accepts
  only `controller_count == 1`, `channels` in `{1,2,4}`, and `banks_per_channel` in `{1,2,4}`; other
  configurations are rejected because multi-controller interleaving and wider fields are not implemented.
- Timing is a deterministic behavioral estimate; no real DDR PHY/command bus/refresh/ECC/row-active tracking
  fidelity; queue depth is validated for config but the current synchronous front-end does not model
  concurrent bank queues/backpressure.
- CPU-vs-DMA contention studies require future CPU memory interception/architectural_fabric; not claimed here.
