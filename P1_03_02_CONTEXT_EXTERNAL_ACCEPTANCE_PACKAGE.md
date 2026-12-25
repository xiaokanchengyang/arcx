# P1-03-02 Context Checkpoint & Cross-Thread Cancel — External Acceptance Package (`8.2`)

- **Document:** `P1_03_02_CONTEXT_EXTERNAL_ACCEPTANCE_PACKAGE.md`
- **Task / Scope:** `TASK 01` — `P1-03-02` Prerequisite `8.2` (`T-CTX-01`–`T-CTX-12`) Independent Technical Acceptance Record
- **Branch:** `phase1-p1-03-02-prerequisites`
- **Latest HEAD Commit:** `6fa38b30d67bf9908bc85f7faa39e1e43b5886f3` (`6fa38b3`, CI Run #59 / `51577867664` / `8/8 SUCCESS` — ordinary Phase 1 CI only, **NOT** Coordinator runtime tests)
- **`8.2` Test Code / Dynamic CI Evidence Baseline:** `650a44ef5ba3d0c31148071439477aaf1d4feb94` (`650a44e`, **GitHub Actions Run #54 / `51291339097`**)
- **Independent Model Technical Review Verdict:** **`ACCEPTED WITH CONDITIONS`** *(GPT-6 independent model technical re-review on Run #54; **NOT** an official OpenAI organizational sign-off or human signature)*
- **Verified Run #54 Job Logs (distinct from Run #59 Phase 1 CI):**
  - Linux Clang: Job `158443076707`
  - Windows Clang: Job `158443075901`
  - Windows MSVC: Job `158443076688`
- **Drift Verification (`650a44e..6fa38b3`):** Confirmed **0 file diffs** (`git diff --exit-code`) across `src/libarcx/core/context.c`, `tests/unit/test_context_checkpoint.c`, `tests/unit/test_tsan_cancel.c`, `cmake/`, `.github/workflows/ci.yml`, `include/arcx/`, and `src/libarcx/libarcx.map`.

---

## 1. Final Verdict & Hard Red Lines

> **Independent Model Technical Review Verdict:** **`ACCEPTED WITH CONDITIONS`** *(GPT-6 independent technical review of Run #54 [`51291339097`]; **NOT** an official OpenAI organizational sign-off)*
>
> **Conditions & Explicit Deferrals Carried Forward:**
> 1. **`M-01` (`CTX-C1`):** Production upper-layer caller integration remains **`NOT STARTED`** (carried into Coordinator / Backend Manager).
> 2. **Platform exclusions:** **Windows ARM64 = `NOT_RUN`**, **macOS = `DEFERRED`**, **Windows `TSan` = `NOT_SUPPORTED`**, **Linux GCC Sanitizer = `NOT_RUN`**.
> 3. **Evidence distinction:** Run #54 (`51291339097`; Jobs `158443076707` Linux Clang, `158443075901` Windows Clang, `158443076688` Windows MSVC) supplies the `8.2` Context Checkpoint test evidence; Run #59 (`51577867664` @ `6fa38b3`) is the latest ordinary Phase 1 CI only.

### Hard Red Lines (Locally Verified at HEAD `b69431e`)

| Guardrail | Required Value | Verified State | Local Evidence |
|---|---|---|---|
| `ARCX_API_FROZEN` | `0` | **`0`** | `CMakeLists.txt:14` (`set(ARCX_API_FROZEN 0)`), `include/arcx/version.h:26` (`#define ARCX_API_FROZEN 0u`) |
| `EXPORT SYMBOLS` | `30/30` | **`30/30`** | `src/libarcx/libarcx.map:1-35` (30 global symbols, `local: *;`), `scripts/verify_pe_exports.ps1:13-44` (30 exact PE entries), `.github/workflows/ci.yml:143,241,779` |
| `API APPROVAL` | `PENDING_APPROVAL` | **`PENDING_APPROVAL`** | Unchanged across `P1_03_02_CONTEXT_CHECKPOINT_AUDIT.md:12`, `docs/PROJECT_STATUS.md:11`, `MANIFEST.md:3` |
| `COORDINATOR 8.3/8.4` | `NOT STARTED` | **`NOT STARTED`** (frozen header v1.0 only, zero `.c` impl) | `b69431e` commit stat (`src/libarcx/coord/coord_internal.h` only) |
| `BACKEND MANAGER C` | `NOT STARTED` | **`NOT STARTED`** | No `src/libarcx/backend/` or `include/arcx/capability.h` |
| `T-SYNC-01`–`T-SYNC-14` | `PLANNED` | **`PLANNED`** | `P1_03_02_PREREQUISITE_TEST_PLAN.md:3,40-105` |
| `8.2` Formal Status | Not self-approved | **`PENDING EXTERNAL ACCEPTANCE`** | This package awaits external approver decision |

### Finding Severity Summary

| Severity | Count | IDs |
|---|---|---|
| **Critical** | **0** | None |
| **High** | **0** | None |
| **Medium** | **1** | `M-01` (Expected pre-integration gap: `CTX-C1` helper is test-local only) |
| **Low** | **6** | `L-01`–`L-06` (Hygiene, minor sub-assertions, unchecked wait returns, poll cap, fatal-join trade-off, missing local raw CI logs) |

---

## 2. Files Reviewed

1. `8.2_INDEPENDENT_REVIEW.md` (L1–134)
2. `P1_03_02_CONTEXT_CHECKPOINT_AUDIT.md` (L1–142)
3. `tests/unit/test_context_checkpoint.c` (L1–707)
4. `tests/unit/test_tsan_cancel.c` (L1–269)
5. `src/libarcx/core/context.c` (L1–535)
6. `CMakeLists.txt` (L1–423)
7. Supporting verification files:
   - `cmake/ArcxSanitizers.cmake` (L1–41)
   - `cmake/ArcxCompilerWarnings.cmake` (L1–34)
   - `.github/workflows/ci.yml` (L1–1207)
   - `src/libarcx/libarcx.map` (L1–35)
   - `include/arcx/version.h` (L1–60)
   - `scripts/verify_pe_exports.ps1` (L1–99)
   - `src/libarcx/platform/platform_posix.c` (L110–150, L810–865)
   - `src/libarcx/platform/platform_win32.c` (L90–130, L425–515)
   - `P1_03_02_PREREQUISITE_TEST_PLAN.md` (L1–111)
   - `docs/PROJECT_STATUS.md` & `MANIFEST.md` (status/run-ID cross-check)

---

## 3. Evidence Provenance: Locally Verifiable vs. CI Summary References Only

**Honesty & Integrity Statement:** This review ran strictly read-only with **no network access**. No raw logs or downloadable artifacts from GitHub Actions Run #54, Run #55, or Run #57 exist in the local repository.

| Evidence Item | Classification | What Exists Locally | What Is NOT Locally Verifiable |
|---|---|---|---|
| Source code, test code, `CMakeLists.txt`, `ArcxSanitizers.cmake`, `ArcxCompilerWarnings.cmake`, `.github/workflows/ci.yml`, `libarcx.map`, `verify_pe_exports.ps1` | **LOCALLY VERIFIABLE** | Full files inspected at HEAD `b69431e`; `0` diffs vs `650a44e` | Runtime execution was not re-run in this read-only review |
| **GitHub Actions Run #54 (`51291339097`)** | **CI SUMMARY REFERENCE ONLY** | Referenced as text summaries in 7 markdown files (`8.1_INDEPENDENT_REVIEW.md`, `8.2_INDEPENDENT_REVIEW.md`, `MANIFEST.md`, `P1_03_02_CONTEXT_CHECKPOINT_AUDIT.md`, `P1_03_02_PLATFORM_SYNC_8_1_R1_REPORT.md`, `P1_03_02_PREREQUISITE_TEST_PLAN.md`, `docs/PROJECT_STATUS.md`) tied to commit `650a44e`, reporting `8/8 SUCCESS` and `14/14 PASS`. **No Run URL is stored in those references.** | Raw job logs, exit codes, compiler output, exact CTest timing logs, artifact hashes, and PE/ELF dump outputs |
| **GitHub Actions Run #55 (`51564313054`)** | **CI SUMMARY REFERENCE ONLY** | Referenced as text summaries tied to commit `e118b39`, reporting `8/8 SUCCESS`. **No Run URL is stored locally.** | Raw job logs and execution artifacts |
| **GitHub Actions Run #57 (`51568967945`)** | **CI SUMMARY REFERENCE ONLY (TASK BASELINE)** | Tied to `b69431e`; raw logs/URL not stored locally and `gh` CLI unavailable | Raw job logs and execution artifacts |
| **GitHub Actions Run #58 (`51571960885`)** | **CI SUMMARY REFERENCE ONLY (TASK BASELINE)** | Tied to `a1c8728` (`8/8 SUCCESS` — doc-change Phase 1 CI, **NOT** Coordinator runtime tests); raw logs/URL not stored locally and `gh` CLI unavailable | Raw job logs and execution artifacts |
| Pre-push local `TSan -R` (`3/3 PASS` at `650a44e`) | **DOC SUMMARY REFERENCE ONLY** | Mentioned in markdown summaries (`P1_03_02_CONTEXT_CHECKPOINT_AUDIT.md:12`, `8.1_INDEPENDENT_REVIEW.md:176`) | No raw log file stored locally in repo |
| Older Phase 0 / `P1-01A` / `P1-02A` / `P1-02B` / `P1-03-01` `.log` files | **LOCALLY PRESENT (HISTORICAL)** | Stored under `tests/phase0/reports/`, `tests/phase1/*_reports/`, `win_logs/` | Predate `8.2` (`P1_03_02_ContextCheckpoint`) and do **not** serve as `8.2` execution evidence |

---

## 4. Production Implementation Audit (`src/libarcx/core/context.c`)

Verified line-by-line against `P1_03_02_CONTEXT_CHECKPOINT_AUDIT.md`:

- `arcx_context_request_cancel()` (`context.c:406-411`): NULL-safe; calls `arcx_plat_atomic_flag_set_release(&ctx->cancel_flag)`.
- `arcx_context_is_cancelled()` (`context.c:413-418`): NULL returns `0`; calls `arcx_plat_atomic_flag_load_acquire(&ctx->cancel_flag)`.
- `arcx_context_reset_cancel()` (`context.c:420-443`): clears `*out_err`; NULL returns `ARCX_STATUS_ERROR` (`ARCX_ERR_INVALID_ARGUMENT`, `-1`); calls `arcx_plat_atomic_flag_clear_seq(&ctx->cancel_flag)`.
  - Verified `clear_seq` memory ordering: POSIX uses `atomic_store_explicit(&flag->value, 0, memory_order_seq_cst)` (`platform_posix.c:133`) with `__ATOMIC_SEQ_CST` fallback (`:135`); Win32 uses `InterlockedExchange(&flag->value, 0L)` (`platform_win32.c:116`).
- `arcx_context_check_checkpoint()` (`context.c:445-531`):
  - Clears `*out_err = NULL` on entry (`:450-452`).
  - `ctx == NULL` -> `ARCX_STATUS_ERROR`, `ARCX_ERR_INVALID_ARGUMENT`, `-1`, `NONE`, `0` (`:453-466`).
  - Cancel checked **first** (`:467-480`): `ARCX_STATUS_CANCELLED`, `ARCX_ERR_CANCELLED`, `-11`, `NONE`, `0` (strictly precedes deadline and clock reads).
  - Deadline guard (`:481`): `if (start_ns > 0u && ctx->limits.max_elapsed_ms > 0u)` — skips clock read when either is `0u` (basis for `CTX-C1` / `M-01`).
  - Clock failure (`now_ns == 0u`, `:482-499`): captures OS error via `arcx_plat_capture_os_error()` and returns `ARCX_STATUS_ERROR`, `ARCX_ERR_INTERNAL`, `-13`, captured domain/code.
  - Clock regression (`now_ns < start_ns`, `:500-513`): returns `ARCX_STATUS_ERROR`, `ARCX_ERR_INTERNAL`, `-14`, `NONE`, `0` (prevents unsigned underflow).
  - Overflow-free deadline check (`:514-528`): `(elapsed_ns / UINT64_C(1000000)) >= ctx->limits.max_elapsed_ms` -> `ARCX_STATUS_ERROR`, `ARCX_ERR_RESOURCE_LIMIT`, `-7`, `NONE`, `0` (no multiplication overflow for any `uint64_t`).
  - Non-expired / disabled -> `ARCX_STATUS_OK` (`:530`).
- `arcx_context_monotonic_now_ns()` (`context.c:533-535`): delegates to `arcx_plat_monotonic_now_ns()`.
- Prior TLS OS-error clearing confirmed in platform layer:
  - POSIX `platform_posix.c:835` (`errno = 0;` before hook/`clock_gettime`), `:838-840` (clears on nonzero hook return), `:848` (fault-injection `arcx_norm_posix_err(inj_err)`), `:852` (clears after fault hook), `:856` (real `clock_gettime()` failure `arcx_norm_posix_err(saved)`, normalizing `0 -> EIO`), `:860` (invalid `timespec` -> `EIO`).
  - Win32 `platform_win32.c:448` (`SetLastError(ERROR_SUCCESS)` before hook/QPF), `:451-453` (clears on nonzero hook return), `:462` / `:478` (fault injection), `:465` / `:482` (clears before QPF/QPC), `:467-470` / `:483-486` (preserves real `GetLastError()` verbatim), `:472,488,496,511,515` (clears on non-API validation/overflow/success).
  - **Minor Audit Cross-Check Note:** `8.2_INDEPENDENT_REVIEW.md:48` cited `platform_posix.c:848` for `0 -> EIO` normalization; `L848` is the fault-injection branch while `L856` is the real `clock_gettime()` failure branch (both normalize `0 -> EIO`).

---

## 5. `T-CTX-01`–`T-CTX-12` Mapping & Assertion Audit

`T-CTX-01`–`T-CTX-11` reside in `tests/unit/test_context_checkpoint.c` using `expect_ok()` (`:120-126`: asserts `ARCX_STATUS_OK` and `err == NULL`) and `expect_err()` (`:128-148`: asserts `st`, `err != NULL`, `category`, `code`, `os_domain`, `os_code`). `T-CTX-12` resides in `tests/unit/test_tsan_cancel.c`.

| Test ID | Function & Exact Lines | Inputs / Setup | Assertions Verified | Notes / Gaps |
|---|---|---|---|---|
| **`T-CTX-01`** | `test_t_ctx_01_cancelled_start_zero_and_nonzero` (`test_context_checkpoint.c:216-248`) | `max_elapsed_ms=5000`, hook `now=1,000,000,000`, `request_cancel(ctx)`; `start_ns=0` (`:226-234`) & `start_ns=500,000,000` (`:235-243`) | Both: `ARCX_STATUS_CANCELLED`, `ARCX_ERR_CANCELLED`, `-11`, `NONE`, `0`; `g_fake_clock_calls == 0u` (`:244`) | `is_cancelled == 1` asserted under `T-CTX-11` |
| **`T-CTX-02`** | `test_t_ctx_02_to_05_deadline_boundaries` (`:250-285`) | `max_elapsed_ms=5000`, `start_ns=1e12`; stale `*out_err` sentinel (`:261-279`); sanity `now=start_ns+250,000,000` (`:281-284`) | Sentinel: `OK`, `err == NULL` (sentinel freed once). Sanity: `OK`, `err == NULL`, `g_fake_clock_calls == 1u` | `max_elapsed_ms == 0` tested under `T-CTX-06` (`:344-347`) |
| **`T-CTX-03`** | `test_t_ctx_02_to_05_deadline_boundaries` (`:286-288`) | `now = start_ns + 5,000,000,000 - 1` (`4,999,999,999 ns`) | `expect_ok`: `OK`, `err == NULL` | Omits `g_fake_clock_calls == 1u` (`L-02`) |
| **`T-CTX-04`** | `test_t_ctx_02_to_05_deadline_boundaries` (`:290-300`) | `now = start_ns + 5,000,000,000` (exact boundary) | `ARCX_STATUS_ERROR`, `ARCX_ERR_RESOURCE_LIMIT`, `-7`, `NONE`, `0` | Exact match to `context.c:515-528` |
| **`T-CTX-05`** | `test_t_ctx_02_to_05_deadline_boundaries` (`:302-322`) | `now = start_ns + 5,000,000,001` (`+1 ns`) & `start_ns + 65,000,000,000` (`+60 s`) | Both: `ARCX_STATUS_ERROR`, `ARCX_ERR_RESOURCE_LIMIT`, `-7`, `NONE`, `0` | Complete |
| **`T-CTX-06`** | `test_t_ctx_06_disabled_deadline_and_c1_guard` (`:328-391`); helper `guarded_checkpoint_c1` (`:156-214`) | Direct API: `(ctx_timed(5000), 0)` (`:339-342`), `(ctx_untimed(0), 123456789)` (`:344-347`). Helper: `(ctx_timed, 0)` (`:349-360`), `(ctx_timed, bad_start=0)` (`:362-372`), `(ctx_untimed, 0)` (`:374-379`), `(ctx_timed, 1e9)` w/ `now=2e9` (`:381-386`) | Direct: both `OK`, `err==NULL`, `calls==0u`. Guard `(timed, 0)`: `ERROR`, `INTERNAL`, `-13`, `calls==0u`. Guard `bad_start`: `bad_start==0`, `ERROR`, `INTERNAL`. Guard untimed: `OK`, `err==NULL`, `calls==0u`. Guard valid: `OK`, `err==NULL`, `calls==1u` | **`M-01`** (test-local helper only), `L-01` (no `err = NULL;` after free at `:360,:372`), `L-02` (omits `os_domain`/`os_code`, `code == -13`, `calls == 1u` on `bad_start`) |
| **`T-CTX-07`** | `test_t_ctx_07_clock_failure_and_os_error_hygiene` (`:393-489`) | Dirty TLS OS error (`EPERM` / `ERROR_ACCESS_DENIED`). (a) hook `0`, no OS err (`:400-412`); (b) hook `0` + `ENOSYS` / `ERROR_GEN_FAILURE` (`:414-439`); (c) `ARCX_INTERNAL_TESTS` native fault hooks: Win32 `QPF` (`ERROR_NOT_SUPPORTED`) & `QPC` (`ERROR_INVALID_FUNCTION`) (`:444-469`), POSIX `CLOCK_GETTIME` (`EIO`) (`:471-482`) | (a) `ERROR`, `INTERNAL`, `-13`, `NONE`, `0`; (b) exact OS domain/code; (c) exact OS domain/code + `g_fault_hits == 1u` | Omits `g_fake_clock_calls == 1u` in (a)/(b); POSIX (c) injects `EIO` rather than also testing `0 -> EIO` normalization (`platform_posix.c:848,856`) (`L-02`) |
| **`T-CTX-08`** | `test_t_ctx_08_clock_anomalies` (`:491-540`) | `now=1` w/ `start=10` & `start=1` (`:499-510`); `now=UINT64_MAX` w/ `start=UINT64_MAX-1000` & `start=1` (`:512-523`); `now=50e9-1` w/ `start=50e9` (`:525-536`) | Regressions: `ERROR`, `INTERNAL`, `-14`, `NONE`, `0`. `1==1`: `OK`. `UINT64_MAX`: `OK` / `RESOURCE_LIMIT (-7)` | Omits `start_ns == UINT64_MAX` case (`L-02`) |
| **`T-CTX-09`** | `test_t_ctx_09_extreme_max_elapsed_ms` (`:542-576`) | `max_elapsed_ms=1` w/ `999,999 ns` & `1,000,000 ns` (`:544-567`); `max_elapsed_ms=UINT64_MAX` w/ `start=1, now=UINT64_MAX` (`:569-571`) | `999,999 ns`: `OK`; `1,000,000 ns`: `RESOURCE_LIMIT (-7), NONE, 0`; `UINT64_MAX`: `OK` (no overflow) | Complete |
| **`T-CTX-10`** | `test_t_ctx_10_cancel_precedence` (`:578-634`) | `request_cancel(ctx)` set (`:586`), plus (a) expired `+60s` (`:588-599`), (b) clock failure `now=0` + `EIO`/`ERROR_GEN_FAILURE` (`:601-617`), (c) clock regression `start-1` (`:619-630`) | All 3: `ARCX_STATUS_CANCELLED`, `ARCX_ERR_CANCELLED`, `-11`, `NONE`, `0`, `g_fake_clock_calls == 0u` | Complete |
| **`T-CTX-11`** | `test_t_ctx_11_single_thread_post_reset` (`:636-679`) | Single-thread cancel -> `reset_cancel` -> checkpoint OK -> re-cancel -> checkpoint `CANCELLED` | `is_cancelled==1` -> `CANCELLED (-11)` -> `reset_cancel==OK, err==NULL` -> `is_cancelled==0` -> `OK` -> `is_cancelled==1` -> `CANCELLED (-11)` | No programmatic `seq_cst` test; verified statically at `platform_posix.c:128-137` & `platform_win32.c:112-117` (`L-02`) |
| **`T-CTX-12`** | `test_tsan_cancel.c`: `signal_worker_polling_active` (`:42-54`), `wait_until_worker_polling` (`:56-70`), `run_worker_poll` (`:72-116`), `main` (`:130-269`) | `4` sequential joined rounds (`:140,142`); `reset_cancel()` strictly at top of `round > 0` after previous join (`:143-163`); mutex+condvar handshake after `>= 64` polls (`:97-100`); `1,000` `request_cancel(ctx)` calls (`:187-189` / `:234-236`); zero `Sleep()` | Win32: `WaitForSingleObject` (`:190`) -> `GetExitCodeThread` (`:197`) -> `CloseHandle` (`:198`) -> `DeleteCriticalSection` (`:200`). POSIX: `pthread_join` (`:237`) -> `pthread_cond_destroy` (`:242`) -> `pthread_mutex_destroy` (`:243`). Post-join: `unexpected_error == 0`, `observed_cancel == 1`, `polls >= 64u`, `is_cancelled == 1` (`:253-260`). Final `arcx_context_destroy(ctx)` (`:265`) | `L-03` (unchecked wait returns), `L-04` (50M poll cap), `L-05` (intentional leak on fatal unjoined path to avoid UAF) |

### Hook Cleanup & Error Lifetime Hygiene

- `test_context_checkpoint.c`: `cleanup_hooks()` (`:94-99`) clears both monotonic and sync fault hooks; every test checks `if (ctx == NULL) return;` prior to hook installation and calls `cleanup_hooks()` before returning; `main()` invokes `cleanup_hooks()` unconditionally (`:698`). `CHECK()` never early-returns. Zero leaks / zero double-frees.
- `test_tsan_cancel.c`: installs no platform hooks; clean lifetime on all normal and recoverable error paths.

---

## 6. Build, CTest, Compiler Warnings & Zero-Suppression Sanitizer Audit

### `CMakeLists.txt`, `cmake/ArcxCompilerWarnings.cmake`, `cmake/ArcxSanitizers.cmake`

- **C Standard & Exports:** Strict C11 (`CMAKE_C_EXTENSIONS OFF`, `CMakeLists.txt:6-8`), `CMAKE_WINDOWS_EXPORT_ALL_SYMBOLS OFF` (`:11`), `C_VISIBILITY_PRESET hidden` (`:84,130`), Linux version script `src/libarcx/libarcx.map` (`:108-114`).
- **Compiler Warnings (`ARCX_WARNINGS_AS_ERRORS=ON`, `CMakeLists.txt:20`):**
  - MSVC / `clang-cl` (`ArcxCompilerWarnings.cmake:14-17`): `/W4 /utf-8 /WX`.
  - GCC / Clang (`ArcxCompilerWarnings.cmake:19-30`): `-Wall -Wextra -Wpedantic -Wconversion -Wshadow -Wcast-qual -Werror=implicit-function-declaration -Werror`.
- **`ARCX_INTERNAL_TESTS` Scoping (Zero Public ABI Impact):** Applied strictly `PRIVATE` on internal standalone white-box test executables only:
  - `test_platform_sync` (`CMakeLists.txt:331`)
  - `test_context_checkpoint` (`CMakeLists.txt:336`)
  - **NOT** defined on `libarcx_shared`, `libarcx_static`, `test_tsan_cancel`, or `test_clock_fault`.
- **CTest Registrations & Unconditional `TIMEOUT`s (14 total tests when `ARCX_ENABLE_LIBARCHIVE=OFF`):**
  - `P1_01A_VersionBuildShared` (`:185`), `P1_01A_VersionBuildStatic` (`:237`), `P1_01A_CliVersionSkeleton` (`:241`)
  - `P1_02A_ErrorModel` (`:271`), `P1_02A_ContextCancel` (`:272`), `P1_02A_CrossThreadCancel` (`:273`, links `Threads::Threads` on non-WIN32 `:274-276`, **`TIMEOUT 60`** `:277`), `P1_02A_ClockFault` (`:297`)
  - `P1_02B_PathParser` (`:321`), `P1_02B_CollisionEngine` (`:322`), `P1_02B_PathMatrix20x4` (`:323`), `P1_02B_PathSecurityFuzz` (`:324`)
  - `P1_05_JsonWriter` (`:327`)
  - `P1_03_02_PlatformSync` (`:330`, **`TIMEOUT 60`** `:332`)
  - `P1_03_02_ContextCheckpoint` (`:335`, **`TIMEOUT 30`** `:337`)
  - Zero `--timeout` overrides on any `ctest` call in `.github/workflows/ci.yml`.
- **Sanitizer Config (`cmake/ArcxSanitizers.cmake`):**
  - `ASAN_UBSAN` (`:20-28`): `-fsanitize=address,undefined -fno-omit-frame-pointer -g -O1` (POSIX GCC/Clang only; `FATAL_ERROR` on Windows/MSVC).
  - `TSAN` (`:29-37`): `-fsanitize=thread -fno-omit-frame-pointer -g -O1` (POSIX GCC/Clang only; `FATAL_ERROR` on Windows/MSVC).
- **Zero TSan Suppressions Verified:** Full grep and file read across `.github/workflows/ci.yml`, `CMakeLists.txt`, `cmake/ArcxSanitizers.cmake`, `tests/unit/test_context_checkpoint.c`, and `tests/unit/test_tsan_cancel.c` confirm **zero** `suppressions=` flags and **zero** `.supp` files anywhere in the repository.
  - `.github/workflows/ci.yml:267-269`: `ASAN_OPTIONS="detect_leaks=1:halt_on_error=1" UBSAN_OPTIONS="print_stacktrace=1:halt_on_error=1" ctest --test-dir build_asan --output-on-failure`
  - `.github/workflows/ci.yml:279-280`: `TSAN_OPTIONS="halt_on_error=1:second_deadlock_stack=1" ctest --test-dir build_tsan --output-on-failure`
  - Local helper scripts `scripts/verify_p1_02a_linux.sh:231` and `scripts/verify_p1_02b_linux.sh:149` likewise use `TSAN_OPTIONS="halt_on_error=1:second_deadlock_stack=1"` with zero suppressions.

---

## 7. Platform & Toolchain Verification Matrix

> **Important Distinction:** CI workflow configuration is **locally verified** from `.github/workflows/ci.yml`. Execution outcomes below come strictly from **markdown CI summary references** (raw logs NOT stored locally).

| Platform / Toolchain | Config in `.github/workflows/ci.yml` | Reported Evidence (Not Raw-Log Verified Locally) | Status |
|---|---|---|---|
| **Linux x86_64 — GCC** | Release `PORTABLE` (`:114-139`), `SYSTEM` (`:211-251`), ELF `30/30` (`:141-154,241-243`), Manifest check (`:28-31`); **`ASan+UBSan` and `TSan` step is guarded by `if: matrix.cc == 'clang'` (`:254`), so GCC does NOT run sanitizers in CI** | Run #54 (`51291339097` @ `650a44e`) & Run #55 (`51564313054` @ `e118b39`) summaries report `8/8 SUCCESS` / `14/14 PASS` | `CI SUMMARY PASS` (raw logs unverified) / Sanitizers `NOT_RUN` on GCC in `ci.yml` |
| **Linux x86_64 — Clang (LLVM 23.1.7 pinned)** | Release `PORTABLE` (`:114-139`), `SYSTEM` (`:211-251`), ELF `30/30`, Debug `ASan+UBSan` (`:259-269`), Debug **Zero-Suppression `TSan`** (`:271-280`), `fuzz_path_engine` (`:282-296`), `P1-03-01` incl. `ASan+UBSan` (`:856-873`) | Run #54 (`51291339097` @ `650a44e`) & Run #55 (`51564313054` @ `e118b39`) summaries report `14/14 PASS` (Release, `ASan+UBSan`, `TSan`); doc summary also cites pre-push local `TSan -R 3/3 PASS` on `650a44e` | `CI SUMMARY PASS` (raw logs unverified) |
| **Windows x64 — MSVC (`cl`)** | Release (`:444-488`) + PE `30/30` (`:490-496`), Debug (`:556-598`) + PE `30/30` (`:600-606`), consumer smoke (`:498-554`). **No sanitizers on Windows.** | Run #54 (`51291339097` @ `650a44e`) & Run #55 (`51564313054` @ `e118b39`) summaries report Debug & Release `14/14 PASS`, PE `30/30` | `CI SUMMARY PASS` (raw logs unverified); `TSan`: **`NOT_SUPPORTED / NOT_RUN`** |
| **Windows x64 — Clang (LLVM 23.1.7 pinned)** | Release (`:444-488`) + PE `30/30` (`:490-496`), Debug (`:556-598`) + PE `30/30` (`:600-606`), consumer smoke (`:498-554`). **No sanitizers on Windows.** | Run #54 (`51291339097` @ `650a44e`) & Run #55 (`51564313054` @ `e118b39`) summaries report Debug & Release `14/14 PASS`, PE `30/30` | `CI SUMMARY PASS` (raw logs unverified); `TSan`: **`NOT_SUPPORTED / NOT_RUN`** |
| **Windows ARM64** | **No runner / job in `.github/workflows/ci.yml`** | None | **`NOT_RUN`** |
| **macOS (x86_64 / arm64)** | **No runner / job in `.github/workflows/ci.yml`** | None | **`DEFERRED / NOT_RUN`** |
| **Run #57 (`51568967945`)** | Reported in task baseline (`b69431e`) | Raw logs not stored locally (`gh` CLI unavailable) | **`CI SUMMARY ONLY`** |
| **Run #58 (`51571960885`)** | Reported in task baseline (`a1c8728`, `8/8 SUCCESS` — doc-change Phase 1 CI, **NOT** Coordinator runtime tests) | Raw logs not stored locally (`gh` CLI unavailable) | **`CI SUMMARY ONLY`** |

---

## 8. Detailed Findings, Impact & Recommended Dispositions

### Critical / High
*None (`0 Critical / 0 High`).*

### Medium

| ID | Location | Exact Finding | Impact | Recommended Disposition |
|---|---|---|---|---|
| **`M-01`** | `tests/unit/test_context_checkpoint.c:156-214` vs. `src/libarcx/core/context.c:481` | `CTX-C1` fail-closed enforcement (`guarded_checkpoint_c1()`, rejecting `lim.max_elapsed_ms > 0u && start_ns == 0u` via public `arcx_context_get_limits()`) exists **only as a `static` test-local helper**. Zero production callers integrate it yet (Backend Manager is `NOT STARTED`). Note precedence difference: `guarded_checkpoint_c1()` checks `max_elapsed_ms > 0u && start_ns == 0u` **before** `cancel_flag`, whereas `arcx_context_check_checkpoint()` checks `cancel_flag` **first** (`context.c:467-480`). | No defect in `8.2` unit tests, but future production callers passing `start_ns == 0u` with `max_elapsed_ms > 0u` would silently skip deadline checking unless they implement `CTX-C1`. | **Keep `OPEN` as mandatory implementation gate** for Backend Manager and all future upper-layer operation entry points; explicitly lock cancel-vs-missing-`start_ns` precedence before landing production wrappers. |

### Low

| ID | Location | Exact Finding | Impact | Recommended Disposition |
|---|---|---|---|---|
| **`L-01`** | `tests/unit/test_context_checkpoint.c:360,366,372,376` | `arcx_error_free(err);` is called without resetting `err = NULL;` before passing `&err` into `guarded_checkpoint_c1()`. | Safe today because `guarded_checkpoint_c1()` initializes `*out_err = NULL;` on entry (`:161-163`), but leaves a stale pointer momentarily in caller scope. | **Optional cleanup** (next test edit): set `err = NULL;` after `arcx_error_free(err);`. |
| **`L-02`** | `tests/unit/test_context_checkpoint.c:286-288,355-371,400-482,491-540,636-679` | Minor omitted sub-assertions: `g_fake_clock_calls == 1u` in `T-CTX-03` & `T-CTX-07` (a)/(b); `os_domain == NONE`/`os_code == 0` in `T-CTX-06` guard `(timed, 0)`; `code == -13`, `os_domain`/`os_code`, and `calls == 1u` on `bad_start`; POSIX `0 -> EIO` normalization test in `T-CTX-07` (c) (`platform_posix.c:848,856`); `start_ns == UINT64_MAX` in `T-CTX-08`; no programmatic `seq_cst` check in `T-CTX-11` (verified statically at `platform_posix.c:128-137`, `platform_win32.c:112-117`). | Negligible risk; core behaviors and static memory-ordering contracts are covered. | **Accept as-is for `8.2`**; optionally tighten in a follow-up test polish pass. |
| **`L-03`** | `tests/unit/test_tsan_cancel.c:49,51-52,60,64,66,68` | Return values of `pthread_mutex_lock`, `pthread_mutex_unlock`, `pthread_cond_signal`, `pthread_cond_wait`, and `SleepConditionVariableCS` are unchecked. | On unexpected OS sync primitive failure, test could hang until CTest `TIMEOUT 60` or mis-synchronize silently. | **Accept for `8.2`**; optionally check return codes in a future test hygiene commit. |
| **`L-04`** | `tests/unit/test_tsan_cancel.c:76-115,253-254` | Hard `50,000,000` poll-iteration cap (`:76`) with fallback signal (`:112-114`) checked against `arg.observed_cancel != 1` (`:253`). | Under extreme host starvation, worker could theoretically finish 50M polls before main calls `request_cancel()`, causing a spurious failure (not a false pass). | **Accept for `8.2`**; monitor for flakiness on heavily loaded CI runners. |
| **`L-05`** | `tests/unit/test_tsan_cancel.c:191-196,238-241` | Fatal unjoined-thread error paths intentionally return `1` without destroying `sync_lock` / `sync_cv` / `ctx` (Win32 still closes `th`). | Intentional fail-safe trade-off: avoids use-after-free if an unjoined worker still touches `arg` or `ctx`. Only reachable if OS join fails. | **Accept as intentional**; optionally add a brief inline comment documenting the UAF-avoidance rationale. |
| **`L-06`** | Local repository | Raw GitHub Actions logs for Run #54 (`51291339097`), Run #55 (`51564313054`), Run #57 (`51568967945`), and Run #58 (`51571960885`) are not stored locally (`gh` CLI unavailable and sandboxed environment has no direct log download). | Reviewer cannot independently verify raw CI logs, compiler warnings, or exact exit codes from local workspace alone. | **Action for External Approver before formal sign-off:** independently inspect and archive raw GitHub Actions logs/URLs for Runs #54/#55/#57/#58. |

---

## 9. Checklist for External Approving Authority (Sign-Off Not Granted Here)

Before formally approving `8.2`, the external approving authority should verify:

1. Remote GitHub Actions raw logs and run URLs for **Run #54 (`51291339097` @ `650a44e`)**, **Run #55 (`51564313054` @ `e118b39`)**, **Run #57 (`51568967945` @ `b69431e`)**, and **Run #58 (`51571960885` @ `a1c8728`)** (`L-06`), confirming `14/14 PASS` across Linux GCC/Clang, Clang `ASan+UBSan`, Clang zero-suppression `TSan`, and Windows MSVC/Clang x64 Debug & Release, plus `30/30` ELF/PE exports.
2. Acceptance of explicit platform deferrals: **Windows ARM64 = `NOT_RUN`**, **Windows `TSan` = `NOT_SUPPORTED / NOT_RUN`**, **Linux GCC sanitizers = `NOT_RUN` in `ci.yml`**, **macOS = `DEFERRED / NOT_RUN`**.
3. Acknowledgement that **`M-01` (`CTX-C1` production caller integration)** remains **`NOT STARTED`** and is carried forward as a mandatory gate into Backend Manager / upper-layer implementation.
4. Confirmation that hard red lines remain enforced: **`ARCX_API_FROZEN = 0`**, **`EXPORT SYMBOLS = 30/30`**, **`API APPROVAL = PENDING_APPROVAL`**, **`COORDINATOR 8.3/8.4 = NOT STARTED`**, **`BACKEND MANAGER C = NOT STARTED`**.

- **Independent Model Technical Review Status:** `ACCEPTED WITH CONDITIONS` *(GPT-6 independent technical review on Run #54 — NOT an official OpenAI organizational endorsement)*
  - Reviewer Record: `GPT-6 independent model technical re-review (Run #54: Linux Clang 158443076707, Windows Clang 158443075901, Windows MSVC 158443076688)`
  - Latest HEAD / Ordinary Phase 1 CI: `6fa38b3` / Run #59 (`51577867664`, `8/8 SUCCESS`)
  - Open Condition: `M-01` (`CTX-C1` production caller integration `NOT STARTED`)
  - Platform Exclusions: `Windows ARM64 = NOT_RUN`, `macOS = DEFERRED`, `Windows TSan = NOT_SUPPORTED`, `Linux GCC Sanitizer = NOT_RUN`
