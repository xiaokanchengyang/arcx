# P0-12 Unified Quality Verification Pipeline (`v1.0.5`)

## Scope
Unified CMake + Ninja + CTest + Sanitizer (`ASan+UBSan`, `TSan`) + `clang-tidy` quality pipeline covering all testable Phase 0 Linux prototypes (`P0-01`..`P0-08`, `P0-10`, `P0-11`; Windows-specific `P0-09` & `P0-11` DLL checks are verified separately via `../run_windows_checks.ps1`). Strictly enforces ISO C11 (`CMAKE_C_EXTENSIONS OFF`), C++17 ABI consumer checks, `-Werror`, SHA-256 verified `libarchive 3.8.11` preparation (`prepare_libarchive.sh`), dual `clang-tidy` failure checks (tool execution + non-Annex-K diagnostics), and unambiguous pipeline exit semantics.

## Exit-Code & Status Semantics (`./run.sh all` vs `./run.sh base`)
- **`./run.sh base`** runs `gcc`, `clang`, `asan`, `tidy`, `exitcheck` and exits **`0` (`BASE_GATES_STATUS=PASS`)** only when all 5 pass (TSan excluded).
- **`./run.sh all`** runs all 6 lanes (`base` + `tsan`) and returns strictly differentiated status & exit codes:
  - `exit 0` → `OVERALL_PIPELINE_STATUS=ALL_GREEN`: all 5 base gates == `0` AND `TSAN_CTEST_RAW_EXIT=0` (`16/16` TSan pass).
  - `exit 20` → `OVERALL_PIPELINE_STATUS=PARTIAL_KNOWN_TSAN_RISK`: all 5 base gates == `0` AND `TSan` failed **solely** on `#10 - P0_07_LocaleGuardAndThreads` due to the unmasked upstream `libarchive` `archive_time.c` / `libc` `mktime` race (never mistaken for `ALL_GREEN`).
  - `exit 1` → `OVERALL_PIPELINE_STATUS=FAIL`: any base gate failed OR any unexpected TSan failure occurred.

## Usage
```bash
./tests/phase0/p0_12_quality_pipeline/run.sh gcc
./tests/phase0/p0_12_quality_pipeline/run.sh clang
./tests/phase0/p0_12_quality_pipeline/run.sh asan
./tests/phase0/p0_12_quality_pipeline/run.sh tidy
./tests/phase0/p0_12_quality_pipeline/run.sh exitcheck
./tests/phase0/p0_12_quality_pipeline/run.sh selftest   # fault-injection + exit semantics (7/7)
./tests/phase0/p0_12_quality_pipeline/run.sh base       # 5 clean base gates -> exit 0
./tests/phase0/p0_12_quality_pipeline/run.sh tsan       # preserves unmasked P0-07 libc race (exit 8)
./tests/phase0/p0_12_quality_pipeline/run.sh all        # all 6 lanes -> exit 20 on PARTIAL_KNOWN_TSAN_RISK
```

## Raw Logs
- `tests/phase0/reports/p0_12_pipeline_summary.log`
- `tests/phase0/reports/p0_12_base_summary.log` (when `./run.sh base` is used)
- `tests/phase0/reports/p0_12_gcc_ctest.log`
- `tests/phase0/reports/p0_12_clang_ctest.log`
- `tests/phase0/reports/p0_12_asan_ubsan_ctest.log`
- `tests/phase0/reports/p0_12_tsan_ctest.log`
- `tests/phase0/reports/p0_12_clang_tidy.log`
- `tests/phase0/reports/p0_12_exit_propagation.log`
- `tests/phase0/reports/p0_12_selftest.log`
