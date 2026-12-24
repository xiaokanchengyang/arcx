# ARCX P1-03-02 `coord_internal.h` v1.0 Independent Adversarial Review

- **Document:** `P1_03_02_COORD_V1_EXTERNAL_REVIEW.md`
- **Review Type:** Internal Independent-Agent Adversarial Review (**NOT** human/external final sign-off)
- **Target Header:** [`src/libarcx/coord/coord_internal.h`](src/libarcx/coord/coord_internal.h) (Frozen v1.0; lines 1–973; zero `.c` implementation files exist)
- **Reviewed HEAD:** `b69431eb03a684083c87853edd93b05462361493` (`phase1-p1-03-02-prerequisites`)
- **Cross-Checked Files:**
  - [`P1_03_02_COORD_HEADER_REVIEW.md`](P1_03_02_COORD_HEADER_REVIEW.md)
  - [`P1_03_02_COORD_HEADER_ISSUES.md`](P1_03_02_COORD_HEADER_ISSUES.md)
  - [`8.3_COORDINATOR_READINESS.md`](8.3_COORDINATOR_READINESS.md)
  - [`P1_03_02_PLATFORM_SYNC_DESIGN.md`](P1_03_02_PLATFORM_SYNC_DESIGN.md)
  - [`P1_03_02_PREREQUISITE_TEST_PLAN.md`](P1_03_02_PREREQUISITE_TEST_PLAN.md)
  - [`src/libarcx/platform/platform.h`](src/libarcx/platform/platform.h) (272 lines), `platform_posix.c` (963 lines), `platform_win32.c` (561 lines)
  - [`include/arcx/types.h`](include/arcx/types.h) (167 lines), [`include/arcx/context.h`](include/arcx/context.h) (156 lines), [`src/libarcx/core/context.c`](src/libarcx/core/context.c) (535 lines)
  - [`src/libarcx/libarcx.map`](src/libarcx/libarcx.map) (35 lines; verified **30/30** exported symbols, lines 3–32)
- **Static Checks Executed (Read-Only):**
  - `gcc -std=c11 -Wall -Wextra -Wpedantic -Wcast-qual -Wconversion -Wsign-conversion -Wstrict-prototypes -Wshadow -Werror` on `coord_internal.h` (default, `-DARCX_INTERNAL_TESTS`, `-DNDEBUG`): exit `0`
  - `clang -std=c11 -Wall -Wextra -Wpedantic -Wcast-qual -Wconversion -Wsign-conversion -Wstrict-prototypes -Wshadow -Wdocumentation -Werror` on `coord_internal.h` (default, `-DARCX_INTERNAL_TESTS`): exit `0`
  - Win32 x64 / ARM64 `/std:c11 /volatile:iso /W4 /WX`: **NOT_RUN** (Linux environment)
- **Hard Redlines Verified:** `ARCX_API_FROZEN = 0`, `EXPORT SYMBOLS = 30/30`, zero Coordinator `.c` files, zero `include/arcx/` edits, zero banned APIs referenced.

---

## 1. Verdict

**Verdict: `CHANGES_REQUIRED`** *(internal independent-agent review — NOT human/external final sign-off)*

`coord_internal.h` v1.0 is structurally sound in its bit layout, state encoding, `end_commit` post-CAS ban, and basic Option A permit design, and compiles cleanly under strict GCC/Clang C11 warnings. However, it **cannot remain frozen as-is for Phases 2–4** because **`5` High** contract contradictions/gaps force Phase 2–4 implementers either to violate stated invariants, introduce C11 UB / NULL dereferences / data races, or silently alter the frozen header without re-review.

| Severity | Count | Issue IDs |
|---|---:|---|
| **Critical** | `0` | — |
| **High** | `5` | `V1E-H-01`, `V1E-H-02`, `V1E-H-03`, `V1E-H-04`, `V1E-H-05` |
| **Medium** | `9` | `V1E-M-01`–`V1E-M-09` |
| **Low** | `5` | `V1E-L-01`–`V1E-L-05` |

> Note: `Critical = 0` reflects that zero `.c` implementation files exist yet. If implemented naively as currently specified, `V1E-H-03`, `V1E-H-04`, and `V1E-H-05` become runtime safety/UB defects.

---

## 2. 11-Dimension Audit Matrix

| # | Audit Dimension | Result | Key Findings |
|---:|---|---|---|
| 1 | 8-state state machine & all legal transitions | **CHANGES_REQUIRED** | `UNINIT`/`ACTIVE`/`DRAINING`/`POISONING`/`POISONED`/`QUARANTINED`/`DESTROYED`/`FINALIZING` (0..7) are complete; however `coord_shutdown.c` lacks a helper to clear `quarantine_reason` on `R1` (`V1E-H-01`), `reset_commit_quarantine` check order & non-`NONE` collision are unspecified (`V1E-M-01`), `coord_shutdown` omits `UNINIT`/`DESTROYED`/sticky `QUARANTINED` rules (`V1E-M-05`). |
| 2 | `coord_ctrl` bit layout, CAS & `uint32_t` ops | **PASS** | `STATE_SHIFT=29u`, `STATE_MASK=0xE0000000`, `COMMIT_MASK=0x1FFFFFFF`; all shifts/masks strictly `uint32_t`, zero signed-shift UB on states `4..7`; 14 `_Static_assert`s in §1 pass (review doc miscounts them as 12: `V1E-L-03`). |
| 3 | Permit lifecycle, ownership & error paths | **PASS_WITH_CONDITIONS** | Option A rules, `ARCX_COORD_COMMIT_PERMIT_INIT`, `owner != c` non-clear, clear-before-CAS-loop, and C11 honesty note are strong. Debug `permit_validate` should explicitly reject `debug_thread_uid == 0u` (`V1E-L-01`). |
| 4 | Active commit counter overflow/underflow | **PASS** | `begin_commit` checks `cnt == 0x1FFFFFFFu` before `cnt + 1u`; `end_commit` checks `cnt == 0u` and illegal states before `cnt - 1u` (calls `latch_poison`). |
| 5 | Shutdown vs Begin Commit races | **PASS_WITH_CONDITIONS** | Internal Option B1 + `FINALIZING (7u)` cleanly blocks new `ACTIVE`/`CLEANUP`, `latch_poison`, and `try_quarantine`. `finish_finalize(0/1)` needs explicit `quarantine_reason != NONE` precondition and exact CAS-failure code (`V1E-M-05`). |
| 6 | Destroy, Reset (R1–R7) & external thread lifecycle | **CHANGES_REQUIRED** | Option A external join is properly required; however `R1` cannot clear `quarantine_reason` via `coord_state.c` (`V1E-H-01`), `memset(NULL, 0, 0)` UB risk & `R2..R6` / Step-4 error code / `test_cnt` preservation gaps exist (`V1E-M-02`), and `reset_commit_quarantine` check order is unspecified (`V1E-M-01`). |
| 7 | Poison, Quarantine & terminal states | **CHANGES_REQUIRED** | `POISONED`/`QUARANTINED` stay terminal, except `budget_try_reserve(bytes == 0)` bypasses terminal-state checks (`V1E-H-03`), `lock_or_poison` conflates `CTX-C1` with OS clock fault (`V1E-H-02`), and `zip_gate_release`/`budget_release`/`in_flight_release` omit `SLEEP_FAIL`/`CLOCK_FAIL` caller-poison policy (`V1E-M-08`). |
| 8 | Waiter, ABA, lost wakeup & `notify_seq` wraparound | **CHANGES_REQUIRED** | 3-domain isolation and `!=`-only comparisons are sound; however `zip_gate_acquire` has `rem_ms` clamp/`start_ns == 0`/`T-CTX-10`/runtime `underflow` gaps (`V1E-M-03`), `in_flight_release` omits `in_flight_slots == NULL` guard (`V1E-H-04`), and `sf_budget_wait_step` omits post-sleep error mappings (`V1E-M-08`). |
| 9 | POSIX/Win32 lock order & deadlock freedom | **PASS_WITH_CONDITIONS** | Zero condvars, zero blocking locks, zero lock nesting, domain check on `m`. Missing `unlock != 0` failure contract after post-`trylock` re-check in `lock_or_poison` (`V1E-M-04`); Win32 compile NOT_RUN (`V1E-L-05`). |
| 10 | Private error code mapping to `arcx_error_category` | **PASS_WITH_CONDITIONS** | `ARCX_COORD_STATUS_BUSY (-2)` is safely isolated from `include/arcx/types.h`. Header review table omits `ERR_RESET_INIT_FAILED (-10)` and `coord_internal.h` omits `BUSY_TIMEOUT` mapping (`V1E-M-03`, `V1E-M-07`). |
| 11 | `ARCX_INTERNAL_TESTS` vs production code boundary | **CHANGES_REQUIRED** | Coordinator test storage/hooks are properly guarded, but `test_cnt` lacks atomic store primitive for `last_*_rc_bits` (`V1E-H-05`), `pause_fn` takes `const` while getters require non-`const` (`V1E-M-06`), `seed_state` bounds are unspecified (`V1E-L-02`), and pre-existing `platform.h:219,225` hooks remain outside the guard (`V1E-M-09`). |

---

## 3. Mandatory Invariant Audit

| Mandatory Invariant | Status | Evidence / Defect |
|---|---|---|
| `end_commit` post-CAS ban on accessing Coordinator | **PASS** | `coord_internal.h:36-37, 594-595`. Succeeding `cas_seq` is strictly last memory access to `c`; `*out_post_state` receives local `next_st` only. |
| `coord_ctrl` and `quarantine_reason` sole ownership by `coord_state.c` | **FAIL** | `coord_internal.h:31-33` mandates sole ownership, but **no helper exists** for `R1` in `coord_shutdown.c` to reset `quarantine_reason` to `ARCX_COORD_QREASON_NONE` (`V1E-H-01`). |
| No direct raw atomic member access | **PASS** *(contract)* | `coord_internal.h:30, 474` and `platform.h:65`. Requires static audit in Phase 2–4 (`T-SYNC-12`). |
| No nesting of `cache_mutex` and `zip_gate_mutex` | **PASS** *(contract)* | `coord_internal.h:29, 481, 490`. Enforced by design and domain split; verify in `T-SYNC-12`. |
| `notify_seq` compared ONLY via `!=` | **PASS** *(contract)* | `coord_internal.h:38, 813`. Enforced by contract; verify in `T-SYNC-12`. |
| `POISONED` / `QUARANTINED` cannot be improperly recovered | **FAIL** | Terminal transitions block recovery, **but** `arcx_coord_budget_try_reserve(c, 0, ...)` returns `*out_acquired = 1, OK` even under `POISONED`/`QUARANTINED`/`DRAINING` (`V1E-H-03`). |
| `FINALIZING` blocks new permits | **PASS** | `coord_internal.h:84, 570, 605-606, 620, 633`. `begin_commit(0/1)`, `latch_poison`, and `try_quarantine` all reject `FINALIZING`. |
| Destroy failure retains diagnostics and fails closed | **PASS_WITH_CONDITIONS** | `coord_internal.h:647-651, 728-731`, though `coord_shutdown` docblock omits explicit Step-4 `life`/`initialized`/`rc_*_destroy` write rules (`V1E-M-05`). |
| Reset R1–R7 obeys transactional boundary | **FAIL** | Steps 1–4 ordering stated, but missing `quarantine_reason` clear helper (`V1E-H-01`), `reset_commit_quarantine` precondition-before-write gap (`V1E-M-01`), and `R2..R6`/Step-4/NULL-`memset` contract gaps (`V1E-M-02`). |
| Private `ARCX_COORD_STATUS_BUSY` never cast to public enum | **PASS** | `coord_internal.h:170-183`; `include/arcx/types.h:31-45` untouched (no `ARCX_ERR_BUSY`). |
| Permit never copied or passed across threads | **PASS** *(contract)* | `coord_internal.h:197-226`. Honest C11 limitation documented; relies on Option A + `T-SYNC-12` + Debug `debug_thread_uid`. |

---

## 4. Detailed Findings

### High Severity

#### `V1E-H-01` — `quarantine_reason` Sole-Ownership Contradiction in Reset `R1`
- **Severity:** High
- **Locations:** `src/libarcx/coord/coord_internal.h:31-33, 525-535, 657-675, 712, 741-746`
- **Evidence:** Line 31–33 declares `coord_state.c` the **sole writer AND reader** of `coord_ctrl` and `quarantine_reason`. `coord_shutdown.c` implements `arcx_coord_reset_after_external_join()` (line 712), whose `R1` contract requires zeroing `quarantine_reason` (line 742). Yet:
  - `arcx_coord_latch_quarantine_reason()` (line 527) forbids passing `ARCX_COORD_QREASON_NONE` and only executes `CAS(NONE -> reason)`.
  - `arcx_coord_reset_commit_uninit()` (lines 661–664) only specifies `CAS (DESTROYED, 0) -> (UNINIT, 0)` and does **not** clear `quarantine_reason`.
- **Failure Scenario:** Phase 3 (`coord_shutdown.c`) faces an impossible three-way bind: (a) write `c->quarantine_reason` directly (violating Invariant 4 and `T-SYNC-12`), (b) leave `quarantine_reason` non-zero (violating `R1` and failing `13-SD-R1` when a sentinel is seeded), or (c) silently modify frozen `coord_internal.h`.
- **Fix Recommendation:** Update `arcx_coord_reset_commit_uninit(c)` contract so `coord_state.c` verifies `coord_ctrl == (DESTROYED, 0)`, clears `quarantine_reason` to `ARCX_COORD_QREASON_NONE` (via `cas_seq` loop — see `V1E-H-05` — before transitioning state), and then executes `CAS((DESTROYED, 0) -> (UNINIT, 0))`. (Alternatively add a dedicated `coord_state.c` helper.)

#### `V1E-H-02` — `arcx_coord_mutex_lock_or_poison()` Conflates `CTX-C1` Caller Bug with Real OS Clock Fault
- **Severity:** High
- **Locations:** `src/libarcx/coord/coord_internal.h:166, 682-685, 695-697, 770-774, 857-858`
- **Evidence:** Lines 683–684 mandate that `lock_or_poison()` return `ARCX_COORD_LOCK_ERR_CLOCK_FAIL (-10)` on `CTX-C1` (`opt_ctx != NULL && max_elapsed_ms > 0 && ctx_start_ns == 0`). Lines 695–697 require callers to distinguish `CLOCK_FAIL` for worker poisoning (`latch_poison(c)`) vs Shutdown quarantine. Meanwhile, `arcx_coord_zip_gate_acquire()` (lines 770–774) explicitly mandates:
  - `CTX-C1` -> `ARCX_COORD_STATUS_INTERNAL`, **NO `latch_poison(c)`** (caller bug);
  - Real OS clock failure (`now == 0` or `now < start_ns`) -> **`latch_poison(c)`** + `ARCX_COORD_STATUS_INTERNAL`.
- **Failure Scenario:** A worker invokes `lock_or_poison(c, m, &p, opt_ctx, 0, 5000)` when `opt_ctx->limits.max_elapsed_ms > 0`. `lock_or_poison` returns `ARCX_COORD_LOCK_ERR_CLOCK_FAIL`. The worker cannot distinguish `CTX-C1` from a real `clock_gettime()` / `QPC` failure, so it either poisons a healthy Coordinator on a caller bug or fails to poison on a real clock failure.
- **Fix Recommendation:** Add a distinct enum value in `arcx_coord_lock_status` (e.g., `ARCX_COORD_LOCK_ERR_CTX_START_MISSING = -11`) or map `CTX-C1` to `ARCX_COORD_LOCK_ERR_INVALID_ARG` (preserving `ARCX_COORD_LOCK_ERR_CLOCK_FAIL` exclusively for `now == 0 || now < start`). Also specify cancel-check precedence (`T-CTX-10`) **before** `CTX-C1`.

#### `V1E-H-03` — `arcx_coord_budget_try_reserve()` `bytes == 0` Short-Circuit Bypasses State Machine and `opt_ctx`
- **Severity:** High
- **Locations:** `src/libarcx/coord/coord_internal.h:844-866`
- **Evidence:** Line 849 states: "`bytes == 0` -> `*out_acquired = 1`, `ARCX_COORD_STATUS_OK` (no lock)." It specifies **no** Coordinator state check, **no** `opt_ctx` cancel/deadline/`CTX-C1` check, **no** `max_wait_ms` budget for `lock_or_poison`, and **no** `unlock != 0` failure path.
- **Failure Scenario:**
  1. Coordinator is `POISONED`, `QUARANTINED`, `DRAINING`, `FINALIZING`, `DESTROYED`, or `UNINIT`; caller invokes `arcx_coord_budget_try_reserve(c, 0, ctx, start_ns, &acq)`. Function returns `*out_acquired = 1, OK`, allowing new work to start in a drained/terminal Coordinator.
  2. `opt_ctx` is already cancelled or past deadline (or violates `CTX-C1`); `bytes == 0` silently returns `OK` instead of `CANCELLED`/`RESOURCE_LIMIT`/`INTERNAL`.
  3. On non-zero `bytes`, if `arcx_plat_mutex_unlock(&c->cache_mutex) != 0` after adding `bytes`, the contract does not mandate resetting `*out_acquired = 0`, calling `latch_poison(c)` (before `end_commit`), and returning `INTERNAL`.
- **Fix Recommendation:** On `bytes == 0`, still enforce `opt_ctx` cancel -> `CTX-C1` -> deadline precedence and require Coordinator state `== ARCX_COORD_ACTIVE` (via `arcx_coord_get_ctrl_snapshot()` or transient `begin_commit(0)`/`end_commit`) before setting `*out_acquired = 1, OK`. Also explicitly specify `lock_or_poison` `max_wait_ms`, `BUSY_TIMEOUT` return mapping, `SLEEP_FAIL`/`CLOCK_FAIL` -> `latch_poison` before `end_commit`, and `unlock != 0` -> `*out_acquired = 0`, `latch_poison`, `end_commit`, `INTERNAL`.

#### `V1E-H-04` — `arcx_coord_in_flight_release()` Lacks `in_flight_slots == NULL` / `in_flight_cap` Guard
- **Severity:** High
- **Locations:** `src/libarcx/coord/coord_internal.h:486-488, 739, 825-842`
- **Evidence:** `arcx_coord_reset_after_external_join()` (line 739) explicitly acknowledges `in_flight_slots == NULL && in_flight_cap != 0` as a possible corrupt state. `arcx_coord_in_flight_release()` (lines 825–842) mentions no guard for `in_flight_slots == NULL`, `in_flight_cap == 0 && in_flight_count > 0`, duplicate matching slots, or `unlock != 0`.
- **Failure Scenario:** If `c->in_flight_slots == NULL` with `c->in_flight_cap > 0u`, scanning `c->in_flight_slots[0..in_flight_cap-1]` under `cache_mutex` immediately causes a NULL dereference (segfault / C11 UB). If `in_flight_cap == 0u` while `in_flight_count > 0u`, corruption goes undetected and Shutdown Step 1 later hangs to `QUARANTINED`.
- **Fix Recommendation:** Specify under `cache_mutex`:
  1. If `(c->in_flight_slots == NULL && c->in_flight_cap > 0u)` or `(c->in_flight_cap == 0u && c->in_flight_count > 0u)`: unlock (if `unlock != 0`, no retry), `latch_poison(c)`, `end_commit`, return `ARCX_COORD_STATUS_INTERNAL`.
  2. If `c->in_flight_cap == 0u && c->in_flight_count == 0u`: unlock, `end_commit`, return `OK` (no-op).
  3. On match: clear the single matching slot, decrement `in_flight_count` once (`break;`); if `in_flight_count` was `0`, corruption -> unlock, `latch_poison(c)`, `end_commit`, `INTERNAL`.
  4. On `unlock != 0`: `latch_poison(c)` (no retry, no `inc_seq`), `end_commit`, return `INTERNAL`.

#### `V1E-H-05` — `arcx_coord_test_counters_atomic` Lacks Atomic Store Primitive (C11 `atomic_init` Data-Race Trap)
- **Severity:** High
- **Locations:** `src/libarcx/coord/coord_internal.h:400-427, 501-503, 964-969`; `src/libarcx/platform/platform.h:109-115`
- **Evidence:** `coord_internal.h:418-419` embeds `last_try_quarantine_rc_bits` and `last_latch_poison_rc_bits` as `arcx_plat_atomic_u32` inside `arcx_backend_coordinator` for race-free concurrent recording during `try_quarantine()` / `latch_poison()` (e.g., `13-SD-Q6`, `13-SD-O4`). However, `platform.h:109-115` provides only `init` (`atomic_init` — **non-atomic** per C11 §7.17.2.2p2!), `load_seq`, `cas_seq`, and `inc_seq` — there is **no `arcx_plat_atomic_u32_store_seq`**.
- **Failure Scenario:** Phase 2 calling `arcx_plat_atomic_u32_init()` to write `last_try_quarantine_rc_bits` / `last_latch_poison_rc_bits` concurrently with another thread's `try_quarantine()` / `latch_poison()` or getter causes **C11 UB and a TSan data race**. Likewise, calling `init()` inside `arcx_coord_reset_test_counters_for_test()` / `reset_waiter_deltas_for_test()` without single-threaded contract is a race hazard. Additionally, round-tripping negative `int32_t` enum values through `uint32_t` via plain cast is implementation-defined in C11 §6.3.1.3p3 (must use `memcpy`).
- **Fix Recommendation:** Mandate a `cas_seq` write helper (or add `arcx_plat_atomic_u32_store_seq` in `platform.h`) plus `memcpy` for `int32_t <-> uint32_t` bit conversion inside `coord_state.c`, and explicitly document whether `reset_test_counters_for_test` / `reset_waiter_deltas_for_test` require external single-threaded synchronization or use `cas_seq` loops.

---

### Medium Severity

#### `V1E-M-01` — `arcx_coord_reset_commit_quarantine()` Check Order & Stale `quarantine_reason` Collision
- **Severity:** Medium
- **Locations:** `src/libarcx/coord/coord_internal.h:665-675`
- **Failure Scenario:** (1) Calling `latch_quarantine_reason()` *before* checking `coord_ctrl == (DESTROYED, 0)` mutates `quarantine_reason` on a rejected call. (2) Collision handling when a stale non-`NONE` `quarantine_reason` exists on `(DESTROYED, 0)` is unspecified. (3) Validation of `reason != ARCX_COORD_QREASON_NONE` (and `1..5`) and `c == NULL -> INVALID_ARG` is unstated.
- **Fix Recommendation:** Mandate check order: `c == NULL -> INVALID_ARG`; `reason` invalid or `NONE -> INVALID_ARG`; verify `load_seq(&c->coord_ctrl) == (DESTROYED, 0)` first (else return per-state error with zero writes); then `CAS(NONE -> reason)`; finally `CAS((DESTROYED, 0) -> (QUARANTINED, 0))`.

#### `V1E-M-02` — `arcx_coord_reset_after_external_join()` C11 `memset(NULL, 0, 0)` UB Risk & `R1`–`R6`/Step-4 Gaps
- **Severity:** Medium
- **Locations:** `src/libarcx/coord/coord_internal.h:736-756`
- **Failure Scenario:**
  1. Calling `memset(c->in_flight_slots, 0, ...)` when `in_flight_slots == NULL && in_flight_cap == 0u` is **C11 §7.24.1p2 UB** (even when `n == 0`); on 32-bit `size_t`, `(size_t)in_flight_cap * 24u` also needs overflow guarding.
  2. Step 2–4 exact return codes (`POISONING/POISONED -> ERR_POISONED`, `QUARANTINED -> ERR_QUARANTINED`, others -> `ERR_NOT_ACTIVE`) are omitted.
  3. `R6` Policy 1 (single rollback `destroy` on `cache_mutex`), per-lock `life`/`initialized` postconditions for `R2`–`R6`, snapshotting `arcx_plat_sync_get_last_diag()` **before** rollback `destroy()`, capturing rollback `destroy()` error from `errno`/`GetLastError()`, and preserving `test_cnt` on `R1` are omitted.
  4. Fail-closed behavior on unexpected `reset_commit_uninit()` failure is omitted.
- **Fix Recommendation:** Specify `if (c->in_flight_cap > 0u)` + overflow-safe check, Step 2–4 error codes, `R2`–`R6` diag-capture rules, `test_cnt` handling on `R1`, and fail-closed commit failure handling.

#### `V1E-M-03` — `arcx_coord_zip_gate_acquire()` Timing, `T-CTX-10`, Error-Mapping & `NDEBUG` Underflow Gaps
- **Severity:** Medium
- **Locations:** `src/libarcx/coord/coord_internal.h:763-792`; `P1_03_02_PLATFORM_SYNC_DESIGN.md:556-558, 578`; `P1_03_02_COORD_HEADER_REVIEW.md:94`
- **Failure Scenario:** Initial vs retry clamping of `lock_max_wait_ms` (up to `60000u`) vs `5000u`; elapsed calculation when `opt_ctx == NULL && start_ns == 0`; short-circuit when `elapsed_ms >= cap_ms` on retry; checking `CTX-C1` before `arcx_context_is_cancelled(opt_ctx)` (violates `T-CTX-10`); exact return mappings for `ERR_BUSY_TIMEOUT`, `ERR_COMMIT_OVERFLOW`, `arcx_context_get_limits()` failure, and `cleanup_waiter:` failures; and `assert(zip_gate_waiters > 0)` disappearing under `-DNDEBUG`.
- **Fix Recommendation:** Capture `local_start_ns = monotonic_now_ns()` if `start_ns == 0` when `lock_max_wait_ms > 0`; clamp `rem_ms` consistently and short-circuit without underflow; check cancel before `CTX-C1`; state exact `map_lock_rc` table; mandate runtime `if (c->zip_gate_waiters == 0u) -> unlock, latch_poison, end_commit, INTERNAL`.

#### `V1E-M-04` — `arcx_coord_mutex_lock_or_poison()` Post-`trylock` `unlock != 0` Gap & `DRAINING` Collapse
- **Severity:** Medium
- **Locations:** `src/libarcx/coord/coord_internal.h:160, 686-699`
- **Failure Scenario:** If immediate post-`trylock` `unlock(m)` fails (`-1`) on POSIX after `coord_ctrl` turned ineligible, returning `ERR_NOT_ACTIVE` tricks an `ACTIVE`-permit caller into re-acquiring a `CLEANUP` permit and locking an `INDETERMINATE` mutex. Also unstated whether `monotonic_now_ns()` is skipped when `max_wait_ms == 0`.
- **Fix Recommendation:** Mandate no retry + `arcx_coord_latch_poison(c)` + return `ARCX_COORD_LOCK_ERR_TRYLOCK_FAIL` on post-`trylock` `unlock != 0`; skip `monotonic_now_ns()` when `max_wait_ms == 0`; document `ERR_NOT_ACTIVE` collapse explicitly.

#### `V1E-M-05` — `arcx_coord_shutdown()` & `arcx_coord_finish_finalize()` Incomplete Contracts in Header
- **Severity:** Medium
- **Locations:** `src/libarcx/coord/coord_internal.h:646-655, 715-733`
- **Failure Scenario:** Header omits `UNINIT -> INVALID_ARG`, `DESTROYED -> OK`, sticky `QUARANTINED` mapping (incl. `QREASON_NONE -> INTERNAL`), Step-4 per-lock `life`/`initialized`/`rc_*_destroy` capture via `arcx_plat_capture_os_error()` + `latch_quarantine_reason(PARTIAL_DESTROY_FAILED)` before `finish_finalize(0)`, and `finish_finalize(0)` precondition (`quarantine_reason != NONE`) + `c == NULL -> INVALID_ARG`.
- **Fix Recommendation:** Mirror full §5.4.2 rules from `P1_03_02_PLATFORM_SYNC_DESIGN.md` concisely into the header docblocks.

#### `V1E-M-06` — `arcx_coord_pause_fn` `const` Mismatch with Test Getters
- **Severity:** Medium
- **Locations:** `src/libarcx/coord/coord_internal.h:889-893, 934-944, 966-969`
- **Failure Scenario:** `arcx_coord_pause_fn` takes `const struct arcx_backend_coordinator *c`, while atomic getters require non-`const` (due to Win32 `InterlockedCompareExchange`), forcing `-Wcast-qual -Werror` violations or `const`-cast UB inside pause hooks.
- **Fix Recommendation:** Change `arcx_coord_pause_fn` parameter to non-`const struct arcx_backend_coordinator *c` (or document passing non-`const` via `user_data`).

#### `V1E-M-07` — Cross-Document Contract Drift Across Frozen Header, Readiness Blueprint & Design Docs
- **Severity:** Medium
- **Locations & Discrepancies:**
  1. `arcx_coord_mutex_lock_or_poison`: 6 params in `coord_internal.h:701-708` vs 5 params in `P1_03_02_PLATFORM_SYNC_DESIGN.md:410-415` and `8.3_COORDINATOR_READINESS.md:272, 290, 294`.
  2. Struct field drift in `8.3_COORDINATOR_READINESS.md:435-450` (`zip_life` vs `zip_gate_life`; non-atomic `arcx_coord_test_counters` vs `arcx_coord_test_counters_atomic`; swapped `in_flight_slots` / `in_flight_cap`).
  3. Missing new prototypes in `8.3_COORDINATOR_READINESS.md:457-459` & `SYNC:373-386`.
  4. Test file name drift (partially addressed in concurrent `TASK A4`: `8.3_COORDINATOR_READINESS.md` & `P1_03_02_PREREQUISITE_TEST_PLAN.md` updated to 5-file layout).
  5. `P1_03_02_COORD_HEADER_REVIEW.md:88-95` error mapping table omits `ARCX_COORD_CTRL_ERR_RESET_INIT_FAILED (-10)`.
- **Fix Recommendation:** Sync all design/blueprint/review docs after the header amendment round.

#### `V1E-M-08` — Missing `SLEEP_FAIL` / `CLOCK_FAIL` / `unlock != 0` / Post-Sleep Contracts in `coord_waiter.c` Prototypes
- **Severity:** Medium
- **Locations:** `src/libarcx/coord/coord_internal.h:794-842, 868-880`
- **Failure Scenario:** `zip_gate_release`, `in_flight_release`, and `budget_release` omit caller `latch_poison` (before `end_commit`) on `SLEEP_FAIL`/`CLOCK_FAIL`; `zip_gate_release` checks `== 0` instead of `!= 1u`; `sf_budget_wait_step` omits post-sleep `begin_commit(0)` error mappings and whether `*out_seq_changed` is zeroed on all errors.
- **Fix Recommendation:** Document all three cleanly in §10.

#### `V1E-M-09` — Pre-Existing `platform.h` Test Hooks Outside `#if defined(ARCX_INTERNAL_TESTS)` (`CH-M-07` Unresolved)
- **Severity:** Medium
- **Locations:** `src/libarcx/platform/platform.h:219, 225`; `src/libarcx/platform/platform_posix.c:813, 884`; `src/libarcx/platform/platform_win32.c:427, 529`
- **Evidence:** `arcx_plat_set_monotonic_hook_for_test` and `arcx_plat_set_random_hook_for_test` remain declared and compiled outside `#if defined(ARCX_INTERNAL_TESTS)` (hidden from shared library `30/30` exports via `libarcx.map` and hidden visibility).
- **Fix Recommendation:** Keep tracked as `CH-M-07`; document precedence between TLS `thread_clock_hook` and process-global `arcx_plat_monotonic_now_ns()`.

---

### Low Severity

| ID | Location | Finding | Fix Recommendation |
|---|---|---|---|
| `V1E-L-01` | `coord_internal.h:212-213, 551-554` | Debug `permit_validate` should explicitly reject `debug_thread_uid == 0u` even if `current_thread_uid()` returned `0u`. | Mandate `permit->debug_thread_uid != 0u && uid != 0u && permit->debug_thread_uid == uid`. |
| `V1E-L-02` | `coord_internal.h:450-457, 928-931` | `seed_state_for_test` omits bounds check when `seed_slot_count > in_flight_cap`, `seed_slots == NULL && count > 0`, tail slot zeroing, and warning against `set_mutex_flags` on uninitialized native mutexes. | Document exact bounds/zero-fill/safety rules. |
| `V1E-L-03` | `P1_03_02_COORD_HEADER_REVIEW.md:24` | Review doc states "12 `_Static_assert`s"; §1 actually has **14** (**23** total in `coord_internal.h`). | Update count when revising review doc. |
| `V1E-L-04` | `coord_internal.h:825-842` | `in_flight_release` has no paired `in_flight_acquire`/`register` prototype (acceptable for 8.3; 8.4 BM requires re-freeze). | Document explicitly as deferred to 8.4 BM re-freeze. |
| `V1E-L-05` | `coord_internal.h:285-309`; `platform.h:147-156` | Win32 x64/ARM64 `/std:c11 /volatile:iso /W4 /WX` compile NOT_RUN on Linux; private diagnostic structs rely on C11 enum size; direct instantiation of `ARCX_COORD_COMMIT_PERMIT_INIT` in `.c` still needed to confirm zero `-Wmissing-field-initializers`. | Run Win32 x64/ARM64 header check after header amendments. |

---

## 5. Required Actions Before Re-Review / Phase 2 Unlock

1. Create a formal Change Proposal fixing all **5 High** findings (`V1E-H-01`–`V1E-H-05`) in `src/libarcx/coord/coord_internal.h` (and `platform.h` only if adding `arcx_plat_atomic_u32_store_seq` instead of a `cas_seq` loop).
2. Resolve or explicitly adjudicate **Medium** findings `V1E-M-01`–`V1E-M-08` (`V1E-M-09` may remain tracked as `CH-M-07`).
3. Sync `P1_03_02_COORD_HEADER_REVIEW.md` and `8.3_COORDINATOR_READINESS.md` with the revised header (`V1E-M-07`, `V1E-L-03`, `V1E-L-04`).
4. Complete Windows MSVC + `clang-cl` standalone header compile checks (`TASK A3` Windows half).
5. Obtain explicit external acceptance for `8.2` (`P1_03_02_CONTEXT_EXTERNAL_ACCEPTANCE_PACKAGE.md`) and re-review the amended `coord_internal.h` **before** starting `coord_state.c`, `coord_shutdown.c`, or `coord_waiter.c`.
