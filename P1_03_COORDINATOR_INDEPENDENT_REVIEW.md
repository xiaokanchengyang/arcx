# ARCX P1-03-02 Coordinator Phase 2–4 Independent Code Review

> [!IMPORTANT]
> **Review Authority Disclaimer:** This document is an **internal independent-agent technical review** performed in read-only mode against the committed tree at `d58c0a9ca164c635888d5f7a564f4a27d641eabf` (`phase1-p1-03-02-prerequisites`). It is **NOT** an external/human organizational sign-off or approval authority.

- **Commit Reviewed:** `d58c0a9ca164c635888d5f7a564f4a27d641eabf` (`phase1-p1-03-02-prerequisites`), *after* `90f0877` (Agent E fixes and test fixture fixes)
- **Working-Tree Exclusion Note:** Uncommitted local changes present at review time (`M CMakeLists.txt`, `M docs/PROJECT_STATUS.md`, `?? tests/unit/test_coord_static_audit.cmake`) are **outside** `d58c0a9` and were **excluded** from this review; `CMakeLists.txt` was inspected via `git show d58c0a9:CMakeLists.txt`.
- **Verdict (at `d58c0a9`):** **`PASS_WITH_CONDITIONS`** (**`0 Critical / 0 High / 1 Medium / 5 Low`**)
- **GitHub Actions CI Status for `d58c0a9`:** **`UNVERIFIED_LOCALLY`** (`gh` CLI unavailable; CI Run #60 results are **not** reported or fabricated here). Prior local results recorded in `P1_03_02_COORDINATOR_PHASE2_4_COMPLETION_REPORT.md` are **not** independently re-executed by this read-only review.

---

## 1. Scope & Checklist Summary

| # | Area | Status | Notes |
|---|---|---|---|
| 1 | `src/libarcx/coord/coord_internal.h` (frozen v1.1 integrity) | **PASS** | `git diff f78b95c d58c0a9 -- src/libarcx/coord/coord_internal.h include/arcx/ src/libarcx/libarcx.map` is empty (**0 bytes modified**). |
| 2 | `src/libarcx/coord/coord_state.c` | **PASS** | `E-M-01` fixed via `g_coord_fault_ordinals[3][3]` (`:120,170-174,940-944`); `end_commit` post-CAS zero-access obeyed (`:451-459`); `cas_seq` + `memcpy` for `test_cnt` (`:50-58,125-129,195-205,1130-1173`); `reset_commit_uninit` (`:687-717`) & `reset_commit_quarantine` (`:719-754`) exact check/write orders; `lock_or_poison` cancel/`CTX-C1`/post-trylock unlock failure (`:788-892`). |
| 3 | `src/libarcx/coord/coord_shutdown.c` | **PASS (1 Low)** | `E-M-02` fixed (`:658-663`); `E-L-03` fixed (`:569-571,582-583`, leaving unused `fail_diag` -> `IR-L-03`); Steps 0–4 & partial-destroy `initialized` preservation (`:411-419,705-712`); R1–R7 transactional rules (`:733-841`); `memset(NULL, 0, 0)` avoided (`:816-822`). |
| 4 | `src/libarcx/coord/coord_waiter.c` | **PASS_WITH_CONDITIONS (1 Med, 3 Low)** | `E-M-04` fixed (`:318-324`); `V11-M-01` (`:205-215,248-255,406-413`), `V11-L-06` (`arcx_coord_now_ns_internal` at `:87,157,210`), `bytes == 0` (`:833-843`), `UINT32_MAX` (`:283`), `-DNDEBUG` runtime underflow guards (`:443-452,507-516`), `in_flight_release` V1E-H-04 guards (`:711-761`), `unlock -> inc_seq -> end_commit` order, and `E-L-04` (`:837,921`) all verified. **Defect:** `90f0877`'s `E-M-03` patch introduced `IR-M-01` (`:340-345`) and `IR-L-01` (`:228-232`). |
| 5 | 5 Test Suites (`test_coord_{state,shutdown,waiter,zip_gate,budget}.c`) | **PASS (1 Low)** | All `90f0877` test fixes (`test_coord_state.c:1138`, `test_coord_shutdown.c:1122`, `test_coord_waiter.c:494-503,572-603,621-652,819-826`) are legitimate bug fixes that **do not** weaken invariants or skip assertions. Static `g_coord_pool` used across suites; zero `malloc`/`calloc`/`realloc`/`detach`/`SKIP` hits. See `IR-L-04` & `IR-L-05`. |
| 6 | ABI, Redlines & `ARCX_INTERNAL_TESTS` Boundary | **PASS** | `include/arcx/` & `src/libarcx/libarcx.map` untouched (`git diff` empty). `ARCX_INTERNAL_TESTS` is attached **only** `PRIVATE` to test executables in `CMakeLists.txt:334,339,344,348,352,356,360`, **never** to `libarcx_shared` or `libarcx_static`. Zero banned API hits (`pthread_cond`, `CONDITION_VARIABLE`, `EnterCriticalSection`, `pthread_mutex_lock(`, `AcquireSRWLock`, `atomic_init`, `std::`, `malloc(`, `calloc(`, `realloc(`, `assert(`) in `src/libarcx/coord/*.c`. |

---

## 2. Detailed Component Verification

### 2.1 `src/libarcx/coord/coord_internal.h` (Frozen v1.1)
- Byte-for-byte identical between `f78b95c` and `d58c0a9` (`git diff` produced 0 lines).
- All Coordinator test types, pause enums, atomic counters, seed structs, and test hooks remain strictly inside `#if defined(ARCX_INTERNAL_TESTS)` (`:342-493`, `:1043-1138`).

### 2.2 `src/libarcx/coord/coord_state.c`
- **`E-M-01` verified fixed:** `g_coord_fault_ordinals[3][3]` (`:120`) increments atomically via `arcx_plat_atomic_u32_inc_seq()` and passes `next_ord - 1u` (`:170-174`); all 9 entries are zeroed via `arcx_coord_u32_store_cas_seq()` inside `arcx_coord_set_mutex_fault_hook_for_test()` (`:940-944`).
- **`end_commit` post-CAS ban verified:** `arcx_plat_atomic_u32_cas_seq(&c->coord_ctrl, &expected, desired)` at `:451` is strictly the last memory access to `c`; `*out_post_state` receives local `next_st` only (`:456-458`). On underflow/illegal state (`:437-444`), calls `arcx_coord_latch_poison(c)` and returns `ARCX_COORD_CTRL_ERR_UNDERFLOW` without modifying `*out_post_state`.
- **`cas_seq` + `memcpy` verified:** `arcx_coord_bits_to_i32()` (`:125-129`) and `arcx_coord_test_cnt_store_rc_internal()` (`:195-205`) use `memcpy`; `reset_test_counters_for_test()` (`:1130-1161`) and `reset_waiter_deltas_for_test()` (`:1163-1173`) use `arcx_coord_u32_store_cas_seq()` (zero `atomic_init` calls).
- **Reset helpers verified:** `reset_commit_uninit()` (`:687-717`) checks `c != NULL` and exact `(DESTROYED, 0)`, clears `quarantine_reason` via `cas_seq` strictly before CAS `(DESTROYED, 0) -> (UNINIT, 0)`, and fails closed on CAS failure. `reset_commit_quarantine()` (`:719-754`) validates `c != NULL`, `(uint32_t)reason` in `1..5`, and exact `(DESTROYED, 0)` before any write, preserves any first non-`NONE` reason (write-once), and CASes `(DESTROYED, 0) -> (QUARANTINED, 0)` fail-closed.
- **`lock_or_poison` verified:** T-CTX-10 precedence 1 (`arcx_context_is_cancelled`) at `:791-793` and `:830-832`; `get_limits()` error maps to `INVALID_ARG` without poison (`:798-800`); `CTX-C1` returns `ARCX_COORD_LOCK_ERR_CTX_START_MISSING (-11)` without poison (`:803-805`); `max_wait_ms == 0` skips `monotonic_now_ns()` (`:809`); real OS clock faults return `CLOCK_FAIL (-10)` without poison (`:811-818,842-850`); `SLEEP_FAIL` returns without poison (`:902-905`); post-trylock eligibility re-check unlocks once and on `unlock != 0` poisons and returns `TRYLOCK_FAIL` without retrying (`:870-886`).

### 2.3 `src/libarcx/coord/coord_shutdown.c`
- **`E-M-02` verified fixed:** Under `#if defined(ARCX_INTERNAL_TESTS)`, synthetic `ARCX_PLAT_INIT_ERR_LIVE_ROLLBACK_FAILED` (`-2`) sets `m->initialized = 1u` (`:658-663`).
- **`E-L-03` verified fixed:** Step 4 destroy failures delegate to `map_quarantined_status(c)` after `arcx_coord_finish_finalize(c, 0)` (`:569-571,582-583`), guaranteeing identical first-call and sticky repeat-call status mapping.
- **Steps 0–4 & R1–R7 verified:**
  - `remaining_ms` evaluated by `eval_shutdown_budget()` (`:130-156`) before `lock_or_poison` (`:262-265`), preventing underflow and never passing `0` to `lock_or_poison`.
  - Partial destroy (`:411-419`) and rollback destroy (`:705-712`) preserve `m->initialized` at its pre-call value on failure.
  - `arcx_plat_sync_get_last_diag()` is read immediately on init failure (`:632`), returning a pointer to TLS diagnostic storage (`platform_posix.c:91-93`, `platform_win32.c:81-83`) before `arcx_plat_capture_os_error()`.
  - `reset_after_external_join()` clears `in_flight_slots` strictly when `c->in_flight_cap > 0u` (`:816-822`), avoiding `memset(NULL, 0, 0)`.
  - `reset_commit_uninit()` failure fails closed without blind-storing or incrementing `reset_count` (`:832-835`).
- **Pre-existing non-blocking notes:** `E-L-01`, `E-L-02`, `E-L-05`, `E-L-06` remain non-blocking defensive/documentation items (note: `fail_with_quarantine()` at `:108-123` latches reason before `try_quarantine()`, which is safe under write-once semantics because `quarantine_reason` is only valid after observing `state == QUARANTINED`, and concurrent winners are reconciled via `map_quarantined_status()`/`rereading_map_state()`).

### 2.4 `src/libarcx/coord/coord_waiter.c`
- **`E-M-04` verified fixed:** `just_registered` defers `ARCX_COORD_PAUSE_REGISTERED_BEFORE_FIRST_SLEEP` until after both `arcx_plat_mutex_unlock()` (`:308`) and `coord_waiter_end_commit()` (`:316`), firing at `:318-324` with **0 locks and 0 permits held**.
- **`E-M-03` partially correct (see `IR-M-01` & `IR-L-01`):** The check at `:385-390` (after waking from `for (;;)` with `p` held and `registered == 1`) is correctly placed and indented. However, `90f0877` also inserted two flawed copies at `:228-232` and `:340-345`.
- **Other v1.1 contracts verified:**
  - `V11-M-01`: `local_start_ns = arcx_coord_now_ns_internal()` captured unconditionally when `lock_max_wait_ms > 0u` (`:209-215`); caller's `start_ns` passed separately as `ctx_start_ns` (`:253,411`).
  - `V11-L-06`: All Coordinator clock reads route through `arcx_coord_now_ns_internal()` (`:87,157,210`).
  - `bytes == 0` (`:833-843`) acquires/releases transient `ACTIVE` permit and checks `end_commit` return (`E-L-04`).
  - `UINT32_MAX` overflow guard checked before `++` while `registered == 0` (`:283-294`).
  - Runtime underflow guards (not `assert`) survive `-DNDEBUG` in both `pred == true` (`:443-452`) and `cleanup_waiter:` (`:507-516`).
  - `in_flight_release()` V1E-H-04 guards (`:711-761`) handle `(NULL, cap>0)`, `(cap==0, count>0)`, `(cap==0, count==0)` no-op, matched slot with `count==0`, and first-match `break;`.
  - Completion order `unlock -> inc_seq -> end_commit` verified in `cleanup_waiter:` (`:530->542->548`), `zip_gate_release` (`:606->615/620->628`), `in_flight_release` (`:780->789/794->802`), and `budget_release` (`:987->996/1001->1009`).
  - Notify sequence comparisons use `!=` only (`:379,670`).
  - `E-L-04` verified in `budget_try_reserve()` (`:837,921`).

### 2.5 Test Suite Spot-Check (`90f0877` Fixes & Hygiene)
- `test_coord_state.c:1138-1145`: Previously asserted `shutdown() == OK` on an already-`DRAINING` instance; now asserts `BUSY` (matching contract) and completes manual finalize/destroy cleanly. **No weakening.**
- `test_coord_shutdown.c:1122`: Added `mutex_attr_destroy_skip = 1u` so `cache_mutex` init's `attr_destroy` succeeds and `zip_gate_mutex` init's `attr_destroy` fails with `EIO` (R5 & R9). **No weakening.**
- `test_coord_waiter.c:819-826`: Same `DRAINING -> BUSY` fix + manual finalize/destroy as `test_coord_state.c:1138`. **No weakening.**
- `test_coord_waiter.c:494-503` (W1e): Eliminated guaranteed deadlock (previously held `zip_gate_mutex` across `test_thread_join()`). Now pauses at `BEFORE_WAITER_CLEANUP_COMMIT`, unlocks `zip_gate_mutex`, releases `cg`, joins `wt`, and asserts `RESOURCE_LIMIT` + `waiters == 0` + clean shutdown. **No weakening.**
- `test_coord_waiter.c:572-603` (W3a) & `:621-652` (W3b): Previously cancelled `ctx` before thread start, so waiter never registered (`waiters == 0`). Now gates on `REGISTERED_BEFORE_FIRST_SLEEP`, switches pause hook to `cg` (via `seq_cst` `rg.hit`/`rg.release` handshake), cancels `ctx`, transitions to `QUARANTINED`/`POISONING`, and verifies `wa.rc == INTERNAL`, `waiters == 1`, and all 4 post-wake deltas == `0`. **No weakening.**
- Static `g_coord_pool` used across suites (LSan-clean on terminal `POISONED`/`QUARANTINED` states); zero `malloc`/`calloc`/`realloc`/`detach`/`SKIP` hits in all 5 files.

---

## 3. Findings

### Medium

#### `IR-M-01` — `coord_waiter.c:340-345`: `end_commit()` Called With No Permit Held (Copy-Paste Defect from `90f0877`)
- **Severity:** **Medium** (not High/Critical because `arcx_coord_end_commit()` rejects `permit->active != 1u`, preventing `coord_ctrl` underflow/poisoning)
- **Location:** `src/libarcx/coord/coord_waiter.c:340-345`
- **Detail:** Inside the unlocked `for (;;)` sleep loop, permit `p` was already released at `:316` (first iteration) or `:382` (subsequent iterations). The mis-indented `E-M-03` block inserted by `90f0877` at `:340-345` calls `coord_waiter_end_commit(c, &p)` without holding any permit:
  ```c
  /* E-M-03: preserve T-CTX-10 cancel precedence immediately after wake. */
  if (opt_ctx != NULL && arcx_context_is_cancelled(opt_ctx) != 0) {
      coord_waiter_end_commit(c, &p);
      exit_rc = ARCX_COORD_STATUS_CANCELLED;
      goto cleanup_waiter;
  }
  ```
- **Concrete Failure Scenario:** If another thread calls `arcx_context_request_cancel(opt_ctx)` in the window between `coord_check_ctx_deadline()` (`:330`) returning `COORD_CTX_OK` and `:341`, the waiter executes `arcx_coord_end_commit(c, &p, NULL)` on a zeroed/inactive permit (returning `ARCX_COORD_CTRL_ERR_INVALID_PERMIT`, ignored) and spuriously increments `c->test_cnt.waiter_end_commit_calls`.
- **Recommended Fix:** Delete `:340-345` (it is redundant with `coord_check_ctx_deadline()` at `:330`, which already checks cancellation first). Keep `:385-390` (where `p` *is* held).

### Low

#### `IR-L-01` — `coord_waiter.c:228-232`: Pre-Registration Cancel Unnecessarily Enters `cleanup_waiter:`
- **Severity:** **Low**
- **Location:** `src/libarcx/coord/coord_waiter.c:228-232`
- **Detail:** On the initial `cap_ms > 0u` check, `registered == 0`, yet cancellation jumps to `goto cleanup_waiter;` instead of returning `ARCX_COORD_STATUS_CANCELLED` directly.
- **Concrete Failure Scenario:** Cancellation between `:197` and `:228` triggers an unnecessary `CLEANUP` permit acquisition, fires `ARCX_COORD_PAUSE_BEFORE_WAITER_CLEANUP_COMMIT`, increments `waiter_begin_commit_ok` and `waiter_lock_attempts`, and locks `zip_gate_mutex`. If `begin_commit(1, &p)` or `lock_or_poison` fails during that unnecessary cleanup trip (e.g., concurrent poison/quarantine/sleep error), the function returns `ARCX_COORD_STATUS_INTERNAL` instead of `ARCX_COORD_STATUS_CANCELLED`.
- **Recommended Fix:** Replace `exit_rc = ARCX_COORD_STATUS_CANCELLED; goto cleanup_waiter;` with `return ARCX_COORD_STATUS_CANCELLED;` (keeping `coord_waiter_end_commit(c, &p);` since `p` *is* held here, matching `:237-241`).

#### `IR-L-02` — `coord_waiter.c`: `end_commit()` Return Value Discarded Outside `budget_try_reserve()`
- **Severity:** **Low**
- **Location:** `src/libarcx/coord/coord_waiter.c:47, 580, 592, 608, 628, 671, 707, 720, 733, 749, 766, 772, 782, 802, 865, 868, 877, 883, 892, 898, 914, 961, 973, 989, 1009`
- **Detail:** `E-L-04` is verified fixed in `arcx_coord_budget_try_reserve()` (`:837,921`). The remaining Layer 2b functions still cast `arcx_coord_end_commit()` to `(void)`. Benign when permits are properly balanced, except for `IR-M-01` where ignoring the return masked an invalid-permit call.

#### `IR-L-03` — `coord_shutdown.c:558-583`: Unused `fail_diag` Local After `E-L-03`
- **Severity:** **Low**
- **Location:** `src/libarcx/coord/coord_shutdown.c:558-583`
- **Detail:** After `E-L-03` switched Step 4 failure returns to `map_quarantined_status(c)`, `fail_diag` is populated but unused (silenced with `(void)fail_diag;`).

#### `IR-L-04` — `tests/unit/test_coord_waiter.c:497, 589, 638`: Dynamic Pause-Hook Swap & Missing Dedicated `E-M-03` Test
- **Severity:** **Low**
- **Location:** `tests/unit/test_coord_waiter.c:497, 589, 638`
- **Detail:** `W1e`, `W3a`, and `W3b` update non-atomic `g_coord_pause_hook`/`g_coord_pause_user_data` while worker thread `wt` is alive. Because the swap occurs strictly between `rg.hit` (acquire) and `rg.release` (release) on `seq_cst` atomics, it is happens-before synchronized (TSan-clean), though it bends the literal `coord_internal.h:1075-1077` wording. Separately, no unit test directly forces the post-wake `E-M-03` cancel-beats-timeout race at `coord_waiter.c:385-390`.

#### `IR-L-05` — `coord_waiter.c:190` & `tests/unit/test_coord_waiter.c:540-548`: Minor Hygiene Notes
- **Severity:** **Low**
- **Location:** `src/libarcx/coord/coord_waiter.c:190`, `tests/unit/test_coord_waiter.c:540-548`
- **Detail:** `just_registered` is declared and toggled outside `#if defined(ARCX_INTERNAL_TESTS)` (harmless dead branch in release builds). In `W2`, the test waits only for `zip_gate_waiters != 0` (`>= 1` waiter) rather than waiting for multiple waiters before releasing/shutting down; final assertions remain deterministic (`waiters == 0`, `commits == 0`, `DESTROYED`), though concurrency interleaving strength can vary by scheduling.

---

## 4. Tracked Open / Deferred Items (Unchanged)

- **`E-L-01`, `E-L-02`, `E-L-05`, `E-L-06`:** Non-blocking defensive/documentation notes carried forward from Agent E review (per `P1_03_02_COORDINATOR_PHASE2_4_COMPLETION_REPORT.md:90`).
- **`CH-M-07` / `V1E-M-09`:** Pre-existing test hooks in `platform.h:219,225` outside `#if defined(ARCX_INTERNAL_TESTS)` (hidden from `30/30` shared library exports; deferred outside Coordinator scope).
- **`V1E-L-04`:** Paired `in_flight_acquire/register` prototype intentionally deferred to `8.4` Backend Manager re-freeze.
- **`M-01` (`CTX-C1`):** Upper-layer production caller integration remains open (`NOT STARTED` pending Backend Manager).

---

## 5. Unverified Platforms & CI Coverage

| Platform / Check | Status |
|---|---|
| GitHub Actions CI on `d58c0a9` (all 8 jobs, e.g. CI Run #60) | **`UNVERIFIED_LOCALLY`** (`gh` CLI unavailable; not fabricated) |
| Windows ARM64 (`/std:c11 /volatile:iso`) | **`NOT_RUN`** |
| macOS (`OPEN-03`) | **`DEFERRED / NOT_RUN`** |
| Windows `TSan` | **`NOT_SUPPORTED / NOT_RUN`** |
| Linux GCC Sanitizers | **`NOT_RUN` in `ci.yml`** (Clang only) |
| Windows `clang-cl` full CTest | **`NOT_RUN` / unverified at `d58c0a9`** (completion report records Windows x64 MSVC & Clang `23.1.7` at `90f0877`, not independently re-run here) |

---

## 6. Verdict & Conditions

**Verdict (at `d58c0a9`): `PASS_WITH_CONDITIONS`** (`0 Critical / 0 High / 1 Medium / 5 Low`)

1. **Before closing P1-03-02 Coordinator Phase 2–4:** Fix **`IR-M-01`** (`coord_waiter.c:340-345`) and ideally **`IR-L-01`** (`coord_waiter.c:228-232`); optionally clean up `IR-L-03` (`fail_diag`) and add a targeted `E-M-03` post-wake cancel test.
2. **External CI Gate:** Verify GitHub Actions CI passes across all 8 jobs after the fix commit (cannot be attested locally without `gh`/CI logs).
3. **API Gate Remains Locked:** `ARCX_API_FROZEN = 0`, `API APPROVAL = PENDING_APPROVAL`, `EXPORT SYMBOLS = 30/30`. Backend Manager remains blocked until formal API approval.

---

## 7. Remediation Addendum (Post-`d58c0a9` Closure Batches)

### 7.1 Batch 1 (`7cf093a` / `492c3bf`)
- **`IR-M-01` (`coord_waiter.c:340-345`):** **FIXED** — removed the redundant, mis-indented `E-M-03` block inside the unlocked `for (;;)` loop (where no permit was held); kept `coord_waiter.c:385-390` (prior line numbers) where `p` is held.
- **`IR-L-01` (`coord_waiter.c:228-232`):** **FIXED** — replaced `goto cleanup_waiter;` (with `registered == 0`) with `coord_waiter_end_commit(c, &p); return ARCX_COORD_STATUS_CANCELLED;`.
- **`T-SYNC-12` Static Audit (`tests/unit/test_coord_static_audit.cmake`):** Added & registered as `P1_03_02_CoordStaticAudit` (`TIMEOUT 15`). Verified positive (`files=4, pub_headers=6, map_symbols=30`) and negative (`7/7` synthetic violations caught).
- **Local Verification (`7cf093a`, `200/200` CTest `PASS`):** Linux 6 configs `120/120` + Windows x64 4 configs `80/80` (`0 warnings / 0 errors`, `PE 30/30`).

### 7.2 Batch 2 (Post-`492c3bf` Low-Item Closure)
- **`IR-L-02` (`coord_waiter.c`):** **FIXED** — changed `coord_waiter_end_commit()` to return `arcx_coord_ctrl_status`; checked return value across every normal/`OK` and non-`INTERNAL` exit path (escalating permit release errors to `ARCX_COORD_STATUS_INTERNAL`); explicitly annotated already-poisoned/`INTERNAL` paths where no further escalation is possible.
- **`IR-L-03` (`coord_shutdown.c`):** **FIXED** — passed `NULL` for `out_diag` in `shutdown_destroy_one()` and deleted unused `fail_diag` local and `(void)fail_diag;`.
- **`IR-L-04` (`tests/unit/test_coord_waiter.c`):** **FIXED** — introduced `dual_pause_gate` installed **once before thread creation** across `W1e`, `W3a`, `W3b` (zero mid-run hook swapping); added deterministic `test_post_wake_cancel_precedence()` (`E-M-03`) simultaneously triggering cancel + deadline expiration at `BEFORE_WAITER_REACQUIRE_COMMIT` after `zip_gate_seq` advances and asserting `ARCX_COORD_STATUS_CANCELLED`.
- **`IR-L-05` (`tests/unit/test_coord_waiter.c`):** **FIXED** — strengthened `W2` to wait deterministically for **all `8/8` waiters** to register (`CHECK(all_registered == 1)`) before cancelling and calling `arcx_coord_shutdown()`. (`just_registered` dead branch in Release remains benign and documented.)
- **Post-Low-Fix Local Linux Verification (6 configs, `120/120` CTest `PASS`):**
  - GCC Debug `20/20` (`11.56s`, ELF `30/30`), GCC Release `20/20` (`11.13s`, ELF `30/30`)
  - Clang Debug `20/20` (`11.58s`, ELF `30/30`), Clang Release `20/20` (`11.45s`, ELF `30/30`)
  - Clang `ASan+UBSan` (`detect_leaks=1`) `20/20` (`12.46s`), Clang zero-suppression `TSan` `20/20` (`17.37s`)
- **Cloud CI & Windows Status Separation:**
  - GitHub Actions **Run #60 (`51698372197`, `8/8 Jobs SUCCESS`)** applies to **`d58c0a9`** (user-reported; `gh` CLI unavailable locally).
  - Post-Low-fix **Windows x64 (`MSVC` / `Clang 23.1.7`) `20/20`** and **GitHub Actions 8-job CI** are **`PENDING_WINDOWS_RERUN` / `PENDING_PUSH`**.
  - **API Approval remains `PENDING_APPROVAL`** (see [`P1_03_02_BACKEND_MANAGER_APPROVAL_SUMMARY.md`](P1_03_02_BACKEND_MANAGER_APPROVAL_SUMMARY.md)).
