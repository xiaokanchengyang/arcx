# P0-12 Unified Quality Verification Pipeline

## Scope
Unified CMake + Ninja + CTest + Sanitizer (`ASan+UBSan`, `TSan`) + `clang-tidy` quality pipeline covering all testable Phase 0 Linux prototypes (`P0-01`..`P0-08`, `P0-10`, `P0-11`; Windows-specific `P0-09` & `P0-11` DLL checks are verified separately via `../run_windows_checks.ps1`). Strictly enforces ISO C11 (`CMAKE_C_EXTENSIONS OFF`), C++17 ABI consumer checks, `-Werror`, exit-code propagation, and zero suppression of third-party sanitizer alerts.

## Usage
```bash
./tests/phase0/p0_12_quality_pipeline/run.sh gcc
./tests/phase0/p0_12_quality_pipeline/run.sh clang
./tests/phase0/p0_12_quality_pipeline/run.sh asan
./tests/phase0/p0_12_quality_pipeline/run.sh tidy
./tests/phase0/p0_12_quality_pipeline/run.sh exitcheck
./tests/phase0/p0_12_quality_pipeline/run.sh tsan
```

## Raw Logs
- `tests/phase0/reports/p0_12_gcc_ctest.log`
- `tests/phase0/reports/p0_12_clang_ctest.log`
- `tests/phase0/reports/p0_12_asan_ubsan_ctest.log`
- `tests/phase0/reports/p0_12_tsan_ctest.log`
- `tests/phase0/reports/p0_12_clang_tidy.log`
- `tests/phase0/reports/p0_12_exit_propagation.log`
