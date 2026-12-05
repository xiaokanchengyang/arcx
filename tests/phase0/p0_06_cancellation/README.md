# P0-06 Cancellation, Timeout & Error Granularity Validation

## Scope
Validates `libarchive 3.8.11` cancellation latency, timeout behavior, high-compression-ratio bomb abort bounds, and error return/errno granularity under ISO C11 (`<stdatomic.h>` + `pthread` trigger + guarded `fork()` child with `RLIMIT_CPU`/`RLIMIT_AS` + parent `waitpid(..., WNOHANG)` `SIGKILL` watchdog).

## Build & Run
```bash
./tests/phase0/p0_06_cancellation/run.sh gcc
./tests/phase0/p0_06_cancellation/run.sh clang
```

## Raw Logs
- `tests/phase0/reports/p0_06_cancellation.log` (GCC 16.2.1)
- `tests/phase0/reports/p0_06_cancellation_clang.log` (Clang 23.1.5)
