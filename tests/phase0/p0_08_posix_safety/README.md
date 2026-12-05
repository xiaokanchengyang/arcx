# P0-08 POSIX Safe Extraction & Compression Input Validation

## Scope
Validates ARCX's POSIX directory-handle-relative safe extraction prototype (`openat`, `mkdirat`, `fstatat`, `renameat`, `renameat2(RENAME_NOREPLACE)`, `unlinkat`, `O_NOFOLLOW`, `O_DIRECTORY`, `O_EXCL`, `O_CLOEXEC`) with heap-allocated component stack (no recursion), staging + Mode A/Mode B commit & rollback, 10 extraction attack vectors, and 3 compression-side input safety checks.

## Build & Run
```bash
./tests/phase0/p0_08_posix_safety/run.sh gcc
./tests/phase0/p0_08_posix_safety/run.sh clang
./tests/phase0/p0_08_posix_safety/run.sh asan
```

## Raw Logs
- `tests/phase0/reports/p0_08_posix_safety.log` (GCC 16.2.1)
- `tests/phase0/reports/p0_08_posix_safety_clang.log` (Clang 23.1.5)
- `tests/phase0/reports/p0_08_posix_safety_asan.log` (Clang ASan+UBSan)
