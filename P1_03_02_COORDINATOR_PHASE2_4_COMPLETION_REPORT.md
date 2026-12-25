# ARCX P1-03-02 Coordinator Phase 2–4 Implementation Completion Report

- **Repository / Branch:** `xiaokanchengyang/arcx` / `phase1-p1-03-02-prerequisites`
- **Starting Baseline:** `6fa38b30d67bf9908bc85f7faa39e1e43b5886f3` (CI Run #59 / `51577867664` / `8/8 SUCCESS` — ordinary Phase 1 CI only)
- **Frozen Contract:** [`src/libarcx/coord/coord_internal.h`](src/libarcx/coord/coord_internal.h) **v1.1** (**0 bytes modified** vs `6fa38b3`)
- **8.2 Acceptance Sync:** [`P1_03_02_CONTEXT_EXTERNAL_ACCEPTANCE_PACKAGE.md`](P1_03_02_CONTEXT_EXTERNAL_ACCEPTANCE_PACKAGE.md) — `ACCEPTED WITH CONDITIONS` (GPT-6 independent technical review of Run #54 [`51291339097`]: Jobs `158443076707` Linux Clang, `158443075901` Windows Clang, `158443076688` Windows MSVC; **NOT** an official OpenAI organizational sign-off; `M-01` `CTX-C1` prod integration remains open)
- **Hard Redlines Verified (`git diff --exit-code 6fa38b3`):**
  - `ARCX_API_FROZEN = 0` · `API APPROVAL = PENDING_APPROVAL`
  - `EXPORT SYMBOLS = 30/30` (exact ELF match on all 4 Linux builds; zero changes to `include/arcx/`, `src/libarcx/libarcx.map`, `src/libarcx/platform/`)
  - Zero Backend Manager files (`include/arcx/capability.h`, `src/libarcx/backend/`, `src/libarcx/capability/` NOT created)
  - Zero banned APIs (`BANNED_HITS= []` across all 3 new `.c` modules)

---

## 1. Delivered Production Modules (3 Files, ~3,011 Lines ISO C11)

| Agent / Branch / Commit | File | Lines | Scope |
|---|---|---:|---|
| Agent A (`coord/phase2-state`, `f181d4c`) | [`src/libarcx/coord/coord_state.c`](src/libarcx/coord/coord_state.c) | 1,214 | All 16 Layer 1 functions + 6 cross-TU internal helpers + all 16 `ARCX_INTERNAL_TESTS` hooks/getters |
| Agent B (`coord/phase3-shutdown`, `b0863aa`) | [`src/libarcx/coord/coord_shutdown.c`](src/libarcx/coord/coord_shutdown.c) | 841 | `arcx_coord_shutdown()` (Steps 0–4, partial destroy) & `arcx_coord_reset_after_external_join()` (R1–R7) |
| Agent C (`coord/phase4-waiter`, `e9d62fa`) | [`src/libarcx/coord/coord_waiter.c`](src/libarcx/coord/coord_waiter.c) | 1,011 | All 6 Layer 2b functions (F-02 Scheme A ZIP gate, SF wait step, `in_flight_release`, BudgetPool reserve/release) |

### Function Implementation Mapping (24/24 Frozen Prototypes + 16/16 Test Hooks)
- **Layer 1 (`coord_state.c`):** `get_ctrl_snapshot`, `latch_quarantine_reason`, `get_quarantine_reason`, `permit_validate`, `init_activate`, `begin_commit`, `end_commit`, `latch_poison`, `publish_gate`, `begin_drain`, `try_quarantine`, `begin_finalize`, `finish_finalize`, `reset_commit_uninit`, `reset_commit_quarantine`, `mutex_lock_or_poison` (16/16).
- **Layer 2a (`coord_shutdown.c`):** `shutdown`, `reset_after_external_join` (2/2).
- **Layer 2b (`coord_waiter.c`):** `zip_gate_acquire`, `zip_gate_release`, `sf_budget_wait_step`, `in_flight_release`, `budget_try_reserve`, `budget_release` (6/6).
- **Internal Hooks (`#if defined(ARCX_INTERNAL_TESTS)`):** `set_pause_hook`, `set_destroy_order_hook`, `set_mutex_fault_hook`, `set_thread_clock_hook`, `seed_state`, `get_state`, `get_commits`, `get_seq_values`, `get_quarantine_reason`, `get_mutex_status`, `get_zip_gate_waiters`, `get_destroy_diags`, `get_reset_diag`, `reset_test_counters`, `reset_waiter_deltas`, `get_test_counters` (16/16).
- **Cross-TU Internal Helpers:** `arcx_coord_now_ns_internal` (all builds) + 5 `ARCX_INTERNAL_TESTS` helpers (`fire_pause`, `get_destroy_order`, `maybe_mutex_fault`, `test_cnt_inc`, `test_cnt_store_rc`).

---

## 2. Delivered Test Suites (5 Files, ~4,500 Lines, Registered in `CMakeLists.txt`)

| CTest Name | File | Timeout | Primary Coverage |
|---|---|---:|---|
| `P1_03_02_CoordState` | [`tests/unit/test_coord_state.c`](tests/unit/test_coord_state.c) | 60 s | 8-state matrix, `T-SYNC-13` A/B/C/H/I, `13J-1..9`, Debug UID & `0u`, `8 x 5000` concurrency, overflow/underflow, `lock_or_poison` (`T-CTX-10`, `CTX-C1` `-11`, `CLOCK_FAIL` `-10`, `DRAINING`, `SLEEP_FAIL`, POSIX `TRYLOCK_FAIL`), `test_cnt` `memcpy` |
| `P1_03_02_CoordShutdown` | [`tests/unit/test_coord_shutdown.c`](tests/unit/test_coord_shutdown.c) | 120 s | `STEP0`, `J`, `K`, `L1`/`L2`, `M`, `N` (partial destroy, Order 1/2, POSIX `EBUSY`), `O1–O4`, `Q1–Q4, Q6`, `R1–R9` (POSIX Branch C + rollback), `SHUTDOWN_SLEEP_ERROR`, `CLOCK_ERROR`, `UNINIT`/`DESTROYED`/`NULL` |
| `P1_03_02_CoordWaiter` | [`tests/unit/test_coord_waiter.c`](tests/unit/test_coord_waiter.c) | 60 s | `W1` (incl. `V11-M-01` timed `opt_ctx`), `W2` (8 concurrent waiters + Shutdown), `W3a`/`W3b`, `Q5`, `sf_budget_wait_step`, `in_flight_release` (`V1E-H-04` NULL/cap/count/stale/dup/`unlock!=0`) |
| `P1_03_02_CoordZipGate` | [`tests/unit/test_coord_zip_gate.c`](tests/unit/test_coord_zip_gate.c) | 60 s | Contention, `UINT32_MAX` overflow, `busy != 1u` corruption, `unlock != 0` in release/`pred==true`/`cleanup_waiter:`, real clock fault bypassing `cleanup_waiter:`, runtime `-DNDEBUG` underflow guard |
| `P1_03_02_CoordBudget` | [`tests/unit/test_coord_budget.c`](tests/unit/test_coord_budget.c) | 60 s | `bytes == 0` across all 8 states & `opt_ctx`, `16/32 MiB` caps, `uint64_t` overflow/underflow, `unlock != 0` reset+poison, `8 x 2000` concurrent stress |

---

## 3. Cross-Platform Build, Test, Sanitizer & ABI Matrix (**190/190 CTest Executions PASS**)

All builds used `-DARCX_WARNINGS_AS_ERRORS=ON` (0 warnings, 0 errors), Ninja, and `ARCX_ENABLE_LIBARCHIVE=OFF` (`19` CTest targets total):

| Toolchain / Build Config | CTest Result | Duration | ABI Exports |
|---|---|---:|---|
| Linux **GCC `16.2.1`** Debug | **19/19 PASS** | 11.59 s | ELF **30/30 exact match** |
| Linux **GCC `16.2.1`** Release | **19/19 PASS** | 10.87 s | ELF **30/30 exact match** |
| Linux **Clang `23.1.7`** Debug | **19/19 PASS** | 11.04 s | ELF **30/30 exact match** |
| Linux **Clang `23.1.7`** Release | **19/19 PASS** | 11.09 s | ELF **30/30 exact match** |
| Linux **Clang `23.1.7`** **`ASan + UBSan`** (`detect_leaks=1:halt_on_error=1`) | **19/19 PASS** | 11.65 s | — |
| Linux **Clang `23.1.7`** **Zero-Suppression `TSan`** (`halt_on_error=1:second_deadlock_stack=1`) | **19/19 PASS** | 16.93 s | — |
| Windows x64 **MSVC `19.52.37032`** Debug (`PORTABLE`, @ `90f0877`) | **19/19 PASS** | 12.37 s | PE **30/30 exact match** |
| Windows x64 **MSVC `19.52.37032`** Release (`PORTABLE`, @ `90f0877`) | **19/19 PASS** | 12.75 s | PE **30/30 exact match** |
| Windows x64 **Clang `23.1.7`** Debug (`PORTABLE`, @ `90f0877`) | **19/19 PASS** | 12.63 s | PE **30/30 exact match** |
| Windows x64 **Clang `23.1.7`** Release (`PORTABLE`, @ `90f0877`) | **19/19 PASS** | 13.00 s | PE **30/30 exact match** |

### Per-Test Coordinator Timings (Linux & Windows x64)

| Test | Linux GCC Dbg | Linux Clang TSan | Win MSVC Dbg | Win MSVC Rel | Win Clang Dbg | Win Clang Rel |
|---|---:|---:|---:|---:|---:|---:|
| `P1_03_02_CoordState` | 10.02 s | 10.18 s | 10.05 s | 10.10 s | 10.09 s | 10.13 s |
| `P1_03_02_CoordShutdown` | 0.05 s | 0.08 s | 0.18 s | 0.21 s | 0.22 s | 0.22 s |
| `P1_03_02_CoordWaiter` | 0.08 s | 0.14 s | 0.17 s | 0.20 s | 0.21 s | 0.21 s |
| `P1_03_02_CoordZipGate` | 0.04 s | 0.12 s | 0.14 s | 0.16 s | 0.16 s | 0.18 s |
| `P1_03_02_CoordBudget` | 0.03 s | 0.24 s | 0.12 s | 0.18 s | 0.19 s | 0.16 s |

### Remaining Unexecuted Platforms (Honest Reporting — Zero Fake `PASS`)
- **Windows `TSan`:** **`NOT_SUPPORTED / NOT_RUN`**
- **Windows ARM64 (`/std:c11 /volatile:iso`):** **`NOT_RUN`**
- **Linux GCC Sanitizers:** **`NOT_RUN` in `ci.yml`** (guarded by `if: matrix.cc == 'clang'`)
- **macOS (`OPEN-03`):** **`DEFERRED / NOT_RUN`**

---

## 4. Agent E Independent Read-Only Review & Post-Review Fixes

**Verdict:** **`PASS_WITH_FIXES`** (`0 Critical / 0 High / 4 Medium / 6 Low`), all 6 cross-TU `extern` signatures verified **byte-for-byte identical**.

- **`E-M-01` (FIXED):** Replaced hardcoded `call_ordinal = 0u` with monotonic per-`(role, phase)` atomic counters in `coord_state.c`, reset inside `arcx_coord_set_mutex_fault_hook_for_test()`.
- **`E-M-02` (FIXED):** In `coord_shutdown.c` (`#if defined(ARCX_INTERNAL_TESTS)`), synthetic `-2` (`ARCX_PLAT_INIT_ERR_LIVE_ROLLBACK_FAILED`) sets `m->initialized = 1u` so `{1, DESTROY_FAILED}` holds cross-platform (incl. Win32 where `InitializeSRWLock` cannot fail natively).
- **`E-M-03` (FIXED):** In `coord_waiter.c` `arcx_coord_zip_gate_acquire()`, added `arcx_context_is_cancelled(opt_ctx)` check right after waking from sleep before `coord_calc_local_rem_ms()` (`T-CTX-10`).
- **`E-M-04` (FIXED):** Moved `ARCX_COORD_PAUSE_REGISTERED_BEFORE_FIRST_SLEEP` in `coord_waiter.c` to **after** `unlock` + `end_commit` (via `just_registered` flag) so the waiter holds **0 locks & 0 permits** when paused.
- **`E-L-03` (FIXED):** Step 4 destroy failure in `coord_shutdown.c` now delegates to `map_quarantined_status(c)` after `finish_finalize(c, 0)` so first-call and repeat-call mappings always match.
- **`E-L-04` (ALREADY PRESENT / VERIFIED):** `budget_try_reserve()` checks `arcx_coord_end_commit()` return code and resets `*out_acquired = 0` on error.
- **Test fixture bugs caught & fixed during first run:** `test_coord_state.c:1138` & `test_coord_waiter.c:807` (expected `OK` instead of `BUSY` on `Shutdown` after direct `begin_drain`), `test_coord_shutdown.c:1122` (`R5` missing `mutex_attr_destroy_skip = 1u`), `test_coord_waiter.c:494` (`W1e` unlocked `zip_gate_mutex` only after `join` — fixed with deterministic `BEFORE_WAITER_CLEANUP_COMMIT` pause), `test_coord_waiter.c:582,625` (`W3a`/`W3b` cancelled before registering — fixed with `REGISTERED_BEFORE_FIRST_SLEEP` pause).
- **Remaining Low / Open Notes:** `E-L-01`, `E-L-02`, `E-L-05`, `E-L-06` (non-blocking defensive/doc notes), `CH-M-07`/`V1E-M-09` (pre-existing `platform.h:219,225` hooks outside `ARCX_INTERNAL_TESTS`), `V1E-L-04` (`in_flight_acquire/register` deferred to `8.4` BM), `M-01` (`CTX-C1` upper-layer production integration).

---

## 5. Manifest & Next Step
- `MANIFEST.md` and `SHA256SUMS.txt` rebuilt and verified via `scripts/verify_manifest_integrity.py` and `sha256sum -c`.
- **Next step:** Push to trigger GitHub Actions CI across **all 8 jobs** (especially Windows x64 MSVC & Clang Debug/Release + PE `30/30` on the new Coordinator implementation and tests!), and keep Backend Manager blocked pending formal API approval.
