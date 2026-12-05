# P0-12 Unified Quality Verification Pipeline Report (`PARTIAL`)

- **Pipeline Directory:** [`../p0_12_quality_pipeline/`](../p0_12_quality_pipeline/)
- **Source Verification Script:** [`../p0_12_quality_pipeline/prepare_libarchive.sh`](../p0_12_quality_pipeline/prepare_libarchive.sh)
- **Raw Logs (`v1.0.5` Re-Run):**
  - [`p0_12_pipeline_summary.log`](p0_12_pipeline_summary.log)
  - [`p0_12_base_summary.log`](p0_12_base_summary.log)
  - [`p0_12_selftest.log`](p0_12_selftest.log)
  - [`p0_12_gcc_ctest.log`](p0_12_gcc_ctest.log)
  - [`p0_12_clang_ctest.log`](p0_12_clang_ctest.log)
  - [`p0_12_asan_ubsan_ctest.log`](p0_12_asan_ubsan_ctest.log)
  - [`p0_12_tsan_ctest.log`](p0_12_tsan_ctest.log)
  - [`p0_12_clang_tidy.log`](p0_12_clang_tidy.log)
  - [`p0_12_exit_propagation.log`](p0_12_exit_propagation.log)
  - Windows Standalone Lane (`v1.0.5` re-run on `C:\ARCX-Windows-Test-v1.0.5`): [`p0_09_windows_env_summary.log`](p0_09_windows_env_summary.log)

---

## 1. Execution Matrix & Status Summary (`PARTIAL`)

| Pipeline Lane | Compiler / Flags | CTest / Tool Outcome | Raw Exit | Classification |
|---|---|---|---:|---|
| GCC Clean (`-std=c11` / `-std=c++17` / `-Werror`) | `gcc 16.2.1`, `g++ 16.2.1` | `16 / 16 Passed` (`13.26 sec`) | `0` | **`PASS`** |
| Clang Clean (`-std=c11` / `-std=c++17` / `-Werror`) | `clang 23.1.5`, `clang++ 23.1.5` | `16 / 16 Passed` (`12.79 sec`) | `0` | **`PASS`** |
| ASan + UBSan (`detect_leaks=1`, `halt_on_error=1`) | `clang 23.1.5` (`-fsanitize=address,undefined -O1`) | `16 / 16 Passed` (`17.41 sec`) | `0` | **`PASS`** *(note: `P0-06` skips `RLIMIT_AS` under ASan shadow memory)* |
| TSan + SHA-256 Verified `libarchive 3.8.11` | `clang 23.1.5` (`-fsanitize=thread -O1`) | `15 / 16 Passed` (`24.78 sec`) | **`8`** | **`PARTIAL`** *(unmasked `P0_07` `libc` `mktime` race warnings, 4 TSan warnings recorded, `2,000` roundtrips `failures=0`)* |
| `clang-tidy` Dual Gate (Exec + Classification, 13 files) | LLVM `23.1.5` | `CLANG_TIDY_TOOL_EXEC_EXIT=0`, `103` Annex-K / **`0` actionable** | `0` | **`PASS`** |
| Failure Exit-Code Propagation | `ctest` + wrapper script | Non-zero verified | `8` (`!= 0`) | **`PASS`** |
| `selftest` Fault-Injection & Exit Semantics (`v1.0.5`) | `./run.sh selftest` | `7 / 7 Passed` (`SELFTEST_FAILURES=0`) | `0` | **`PASS`** |
| `./run.sh base` (5 Base Quality Gates) | GCC + Clang + ASan/UBSan + Tidy + ExitCheck | `BASE_GATES_STATUS=PASS` | `0` | **`PASS`** |
| `./run.sh all` (Full Pipeline + TSan Risk Gate) | All 6 Linux lanes (`base` + `tsan`) | `OVERALL_PIPELINE_STATUS=PARTIAL_KNOWN_TSAN_RISK` | **`20`** | **`PARTIAL`** |
| Windows Standalone Runner (`run_windows_checks.ps1`) | `clang 23.1.4` + `cl 19.52.37029` | `12 / 12` builds & runs (`v1.0.5` NTFS re-run) | `0` | **`PASS`** |
| macOS CI / Dylib / APFS | — | Not run in Phase 0 | — | **`DEFERRED`** |

---

## 2. `v1.0.5` Exit-Code Semantics & Error-Propagation Fixes (`TASK-01` & `TASK-02`)

1. **`clang-tidy` Dual Gate (`run_clang_tidy()`):**
   - Tool execution status (`CLANG_TIDY_TOOL_EXEC_EXIT`) and diagnostic classification counts (`TOTAL_DIAGNOSTIC_WARNINGS`, `LINUX_GLIBC_NO_ANNEX_K_ADVISORY`, `ACTIONABLE_NON_ANNEX_K_WARNINGS`) are recorded separately and never conflated.
   - Missing `clang-tidy` binary (`exit=127`), missing/malformed `.clang-tidy` configuration (`--dump-config` non-zero check), CMake configure failure, or any per-file non-zero tool exit status sets `CLANG_TIDY_TOOL_EXEC_EXIT != 0`.
   - Gate requires **both** `CLANG_TIDY_TOOL_EXEC_EXIT == 0` **and** `ACTIONABLE_NON_ANNEX_K_WARNINGS == 0`; raw diagnostics remain 100% unfiltered.
2. **Three-State Overall Pipeline Exit Semantics (`./run.sh base` & `./run.sh all`):**
   - `./run.sh base`: Runs the 5 base quality gates (`gcc`, `clang`, `asan`, `tidy`, `exitcheck`); exits `0` (`BASE_GATES_STATUS=PASS`) only when all 5 pass.
   - `./run.sh all`: Runs all 6 lanes (`base` + `tsan`) and routes results through `evaluate_pipeline_status()`, distinguishing three explicit outcomes:
     - `exit 0` (`ALL_GREEN`): All 5 base gates `== 0` **and** `TSAN_CTEST_RAW_EXIT == 0`.
     - `exit 20` (`PARTIAL_KNOWN_TSAN_RISK`): All 5 base gates `== 0`, and TSan failed **strictly** on `#10 - P0_07_LocaleGuardAndThreads` with unmasked `archive_time.c` / `libc` TZ warnings recorded (`15/16` other suites passed).
     - `exit 1` (`FAIL`): Any base gate failed (`!= 0`) or TSan failed outside the isolated known `P0_07` signature.
3. **Automated Fault-Injection & Exit-Code Verification (`./run.sh selftest` — `7 / 7 Passed`):**
   - `[SELFTEST 1]` `missing_clang_tidy_bin`: `gate_rc=1`, `tool_exec=127`
   - `[SELFTEST 2]` `invalid_clang_tidy_config`: `gate_rc=1`, `tool_exec=1`
   - `[SELFTEST 3]` `single_file_exec_failure`: `gate_rc=1`, `tool_exec=2`, `actionable_warn=0` (directly prevents the `v1.0.4` blind spot)
   - `[SELFTEST 4]` `status_all_green`: `rc=0`, `status=ALL_GREEN`
   - `[SELFTEST 5]` `status_partial_known_risk`: `rc=20`, `status=PARTIAL_KNOWN_TSAN_RISK`
   - `[SELFTEST 6]` `status_unexpected_tsan`: `rc=1`, `status=FAIL`
   - `[SELFTEST 7]` `status_tidy_gate_fail`: `rc=1`, `status=FAIL`

---

## 3. Reproducibility Hardening & Unmasked Diagnostics

1. **`prepare_libarchive.sh` (Version & SHA-256 Enforced):**
   - Eliminated pre-extracted `/tmp/libarchive-3.8.11` dependencies from both `p0_07_locale/run.sh` and `p0_12_quality_pipeline/run.sh`.
   - Enforces upstream tarball SHA-256 `a3dc0872b1b39da34dc18ef1b944f0f11ffd37425d70ae04be679279f1cf43d2` and `ARCHIVE_VERSION_NUMBER=3008011` (`3.8.11`) prior to TSan static compilation into `build/third_party/`.
2. **Transparently Retained Linux `glibc` Advisory Warnings (`103` total, `0` suppressed):**
   - All `103` remaining warnings in [`p0_12_clang_tidy.log`](p0_12_clang_tidy.log) are `clang-analyzer-security.insecureAPI.DeprecatedOrUnsafeBufferHandling` (`snprintf`/`fprintf`/`memcpy`/`memset`) due to `glibc` omitting C11 Annex K (`*_s`); `ACTIONABLE_NON_ANNEX_K_WARNINGS=0`.
3. **TSan Unmasked `P0_07` `libc` Timezone Warnings (`TSAN_CTEST_RAW_EXIT=8`):**
   - `15/16` suites pass cleanly under TSan; `P0_07` completes all `2,000` roundtrips (`failures=0`) while preserving `libarchive`'s `mktime`/`localtime_r` (`archive_time.c:80,102`) -> `libc.so.6` `__tzstring` TSan warnings verbatim (see [`P0_07_RISK_CLOSURE_REPORT.md`](P0_07_RISK_CLOSURE_REPORT.md)).
