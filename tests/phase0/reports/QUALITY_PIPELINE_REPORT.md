# P0-12 Unified Quality Verification Pipeline Report

- **Pipeline Directory:** [p0_12_quality_pipeline](file:///home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack/tests/phase0/p0_12_quality_pipeline)
- **Raw Logs:**
  - [p0_12_gcc_ctest.log](file:///home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack/tests/phase0/reports/p0_12_gcc_ctest.log)
  - [p0_12_clang_ctest.log](file:///home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack/tests/phase0/reports/p0_12_clang_ctest.log)
  - [p0_12_asan_ubsan_ctest.log](file:///home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack/tests/phase0/reports/p0_12_asan_ubsan_ctest.log)
  - [p0_12_tsan_ctest.log](file:///home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack/tests/phase0/reports/p0_12_tsan_ctest.log)
  - [p0_12_clang_tidy.log](file:///home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack/tests/phase0/reports/p0_12_clang_tidy.log)
  - [p0_12_exit_propagation.log](file:///home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack/tests/phase0/reports/p0_12_exit_propagation.log)

---

## 1. Execution Matrix & Status Summary (`PARTIAL`)

| Pipeline Lane | Compiler / Flags | CTest Outcome | Raw Exit | Classification |
|---|---|---|---:|---|
| GCC Clean (`-std=c11` / `-std=c++17` / `-Werror`) | `gcc 16.2.1`, `g++ 16.2.1` | `16 / 16 Passed` (`13.09 s`) | `0` | **`PASS`** |
| Clang Clean (`-std=c11` / `-std=c++17` / `-Werror`) | `clang 23.1.5`, `clang++ 23.1.5` | `16 / 16 Passed` (`12.87 s`) | `0` | **`PASS`** |
| ASan + UBSan (`detect_leaks=1`, `halt_on_error=1`) | `clang 23.1.5` (`-fsanitize=address,undefined -O1`) | `16 / 16 Passed` (`18.65 s`) | `0` | **`PASS`** *(note: `P0-06` skips `RLIMIT_AS` under ASan shadow memory)* |
| TSan + Instrumented `libarchive 3.8.11` | `clang 23.1.5` (`-fsanitize=thread -O1`) | `15 / 16 Passed` (`23.56 s`) | **`8`** | **`PARTIAL`** *(unmasked `P0_07` `libc` `mktime` race warnings, exit=66)* |
| `clang-tidy` Static Analysis (13 source files) | LLVM `23.1.5` | Executed on all 13 files | `0` | **`PASS` (advisory)** — 150 findings categorized below |
| Failure Exit-Code Propagation | `ctest` + wrapper script | Non-zero verified | `8` (expect !=0) | **`PASS`** |

---

## 2. Classification of Warnings, Environment Limits & Known Upstream Issues

1. **ASan/TSan Shadow Memory vs `setrlimit(RLIMIT_AS)` (Real Finding):**
   Initial ASan run of `P0_06_CancellationAndTarGz` failed (`mmap ENOMEM`) because `RLIMIT_AS=512 MiB` is below ASan's multi-terabyte shadow mapping. Guarded `RLIMIT_AS` under `#ifdef ARCX_UNDER_SHADOW_SAN` while keeping `RLIMIT_CPU=15s` + `waitpid` `SIGKILL` watchdog active.
2. **TSan Unmasked `P0_07` `libc` Timezone Warnings (`TSAN_CTEST_RAW_EXIT=8`):**
   Zero suppressions added. `15/16` suites passed TSan cleanly; `P0_07` completed all 2,000 roundtrips (`failures=0`) while preserving `libarchive`'s 3 `mktime`/`localtime_r` (`archive_time.c:80,102`) -> `libc.so.6` `__tzstring` TSan reports.
3. **`clang-tidy` Breakdown (150 warnings across 13 files):**
   - `99` `clang-analyzer-security.insecureAPI.DeprecatedOrUnsafeBufferHandling`: Linux `glibc` lacks C11 Annex K (`memcpy_s`/`snprintf_s`); noise on Linux POSIX builds.
   - `15` `bugprone-signed-bitwise`, `15` `bugprone-implicit-widening-of-multiplication-result`, `8` `bugprone-multi-level-implicit-pointer-conversion`, `5` `bugprone-suspicious-realloc-usage`, `4` `clang-analyzer-unix.StdCLibraryFunctions`, `1` `InvalidPtr`, `1` `Padding`, `1` `DeadStores`, `1` `NullPointerArithm` (`p0_02_format_matrix/src/main.c:228`).
   - **CI Gate Rule for `0.1`+:** Production `src/` MUST enable `-Werror` + clean `realloc` temporary pointer checks + zero `DeadStores`/`NullPointerArithm`/`InvalidPtr`, while configuring the Linux Annex K profile cleanly.
4. **Windows Platform Lane:** `P0-09` (Windows NTFS safety) and `P0-11` (Windows DLL ABI) were validated natively via standalone [`run_windows_checks.ps1`](../run_windows_checks.ps1) (`clang 23.1.4` + MSVC `cl 19.52.37029`, all `12/12` `RC=0`; see [`WINDOWS_SAFETY_AND_NTFS_VALIDATION.md`](WINDOWS_SAFETY_AND_NTFS_VALIDATION.md)). Integration into the unified cross-platform CTest CI matrix begins in `0.1`.
