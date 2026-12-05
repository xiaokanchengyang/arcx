# P0-12 Unified Quality Verification Pipeline Report (`PARTIAL`)

- **Pipeline Directory:** [`../p0_12_quality_pipeline/`](../p0_12_quality_pipeline/)
- **Source Verification Script:** [`../p0_12_quality_pipeline/prepare_libarchive.sh`](../p0_12_quality_pipeline/prepare_libarchive.sh)
- **Raw Logs:**
  - [`p0_12_pipeline_summary.log`](p0_12_pipeline_summary.log)
  - [`p0_12_gcc_ctest.log`](p0_12_gcc_ctest.log)
  - [`p0_12_clang_ctest.log`](p0_12_clang_ctest.log)
  - [`p0_12_asan_ubsan_ctest.log`](p0_12_asan_ubsan_ctest.log)
  - [`p0_12_tsan_ctest.log`](p0_12_tsan_ctest.log)
  - [`p0_12_clang_tidy.log`](p0_12_clang_tidy.log)
  - [`p0_12_exit_propagation.log`](p0_12_exit_propagation.log)
  - Windows Standalone Lane: [`p0_09_windows_env_summary.log`](p0_09_windows_env_summary.log)

---

## 1. Execution Matrix & Status Summary (`PARTIAL`)

| Pipeline Lane | Compiler / Flags | CTest / Tool Outcome | Raw Exit | Classification |
|---|---|---|---:|---|
| GCC Clean (`-std=c11` / `-std=c++17` / `-Werror`) | `gcc 16.2.1`, `g++ 16.2.1` | `16 / 16 Passed` (`11.34 s`) | `0` | **`PASS`** |
| Clang Clean (`-std=c11` / `-std=c++17` / `-Werror`) | `clang 23.1.5`, `clang++ 23.1.5` | `16 / 16 Passed` (`13.09 s`) | `0` | **`PASS`** |
| ASan + UBSan (`detect_leaks=1`, `halt_on_error=1`) | `clang 23.1.5` (`-fsanitize=address,undefined -O1`) | `16 / 16 Passed` (`17.81 s`) | `0` | **`PASS`** *(note: `P0-06` skips `RLIMIT_AS` under ASan shadow memory)* |
| TSan + SHA-256 Verified `libarchive 3.8.11` | `clang 23.1.5` (`-fsanitize=thread -O1`) | `15 / 16 Passed` (`18.71 s`) | **`8`** | **`PARTIAL`** *(unmasked `P0_07` `libc` `mktime` race warnings, exit=66)* |
| `clang-tidy` Static Analysis & Classification Gate (13 files) | LLVM `23.1.5` | `103` Annex-K advisory / **`0` actionable** | `0` | **`PASS`** |
| Failure Exit-Code Propagation | `ctest` + wrapper script | Non-zero verified | `8` (`!= 0`) | **`PASS`** |
| Windows Standalone Runner (`run_windows_checks.ps1`) | `clang 23.1.4` + `cl 19.52.37029` | `12 / 12` builds & runs | `0` | **`PASS`** |
| macOS CI / Dylib / APFS | — | Not run in Phase 0 | — | **`DEFERRED`** |

---

## 2. Reproducibility Hardening (Zero Implicit `/tmp` Dependencies)

1. **`prepare_libarchive.sh` (Version & SHA-256 Enforced):**
   - Eliminated fragile pre-extracted `/tmp/libarchive-3.8.11` dependencies from both `p0_07_locale/run.sh` and `p0_12_quality_pipeline/run.sh`.
   - Enforces exact upstream tarball SHA-256 `a3dc0872b1b39da34dc18ef1b944f0f11ffd37425d70ae04be679279f1cf43d2` and verifies `ARCHIVE_VERSION_NUMBER=3008011` (`3.8.11`) inside `libarchive/archive.h` prior to TSan static compilation into `build/third_party/` (automatically fetches over HTTPS if cache/seed tarball absent, or enforces `ARCX_OFFLINE=1` strictly).
2. **Failure Log & Exit-Code Preservation:**
   - `./run.sh all` captures exact exit codes across all 6 Linux lanes (`GCC_CTEST_EXIT`, `CLANG_CTEST_EXIT`, `ASAN_UBSAN_CTEST_EXIT`, `CLANG_TIDY_GATE_EXIT`, `EXIT_PROPAGATION_CHECK_EXIT`, `TSAN_CTEST_RAW_EXIT`) into `p0_12_pipeline_summary.log` and never masks non-zero sanitizer or analyzer failures.

---

## 3. Classification of `clang-tidy` & Sanitizer Diagnostics (Zero Masking)

1. **Actionable Hygiene Fixes Applied Across Phase 0 Sources (`51 -> 0` non-Annex-K warnings):**
   - `p0_02_format_matrix`: Added explicit `!buf` guard before pointer arithmetic (`NullPointerArithm`), explicit `size_t` / unsigned bitmasks;
   - `p0_03_filter_matrix` & `p0_06_cancellation`: Fixed implicit int->`size_t` multiplication widening and signed bitwise shifts;
   - `p0_07_locale`: Copied `setlocale()` string buffers prior to subsequent `setlocale()` calls (`cert.env.InvalidPtr`);
   - `p0_08_posix_safety`: Removed redundant `DeadStores` in hardlink check and added `< 0` fd guards before `dup`/`openat`/`symlinkat`/`fstat` (`unix.StdCLibraryFunctions`);
   - `p0_10_path_normalization`: Replaced direct `realloc` assignments with safe temporary pointer checks (`bugprone-suspicious-realloc-usage`), fixed `unsigned int` `utf8proc` flags (`signed-bitwise` & `EnumCastOutOfRange`), explicit `(void *)`/`(char **)` casts, and zero-padding field ordering;
   - `p0_11_abi_prototype`: Explicit unsigned shifts and `uint64_t` multiplication casts.
2. **Transparently Retained Linux `glibc` Advisory Warnings (`103` total, `0` suppressed):**
   - All `103` remaining warnings in `p0_12_clang_tidy.log` are `clang-analyzer-security.insecureAPI.DeprecatedOrUnsafeBufferHandling` (`snprintf`/`fprintf`/`memcpy`/`memset`), emitted because GNU `glibc` does not implement C11 Annex K (`*_s`). `run.sh tidy` logs all `103` diagnostics transparently while failing (`exit 1`) on **any** non-Annex-K finding (`ACTIONABLE_NON_ANNEX_K_WARNINGS=0`).
3. **TSan Unmasked `P0_07` `libc` Timezone Warnings (`TSAN_CTEST_RAW_EXIT=8`):**
   - `15/16` suites pass cleanly under TSan; `P0_07` completes all `2,000` roundtrips (`failures=0`) while preserving `libarchive`'s `mktime`/`localtime_r` (`archive_time.c:80,102`) -> `libc.so.6` `__tzstring` TSan diagnostics verbatim (see [`P0_07_RISK_CLOSURE_REPORT.md`](P0_07_RISK_CLOSURE_REPORT.md)).
