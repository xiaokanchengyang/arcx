# ARCX P1-03-02 Coordinator Internal Header Review & Phase 1 Interface Freeze

- **Document Status:** `PHASE_1_COMPLETE / READY_FOR_INDEPENDENT_REVIEW`
- **Target Header:** [`src/libarcx/coord/coord_internal.h`](src/libarcx/coord/coord_internal.h) (Candidate v1.1 Freeze — see [`P1_03_02_COORD_V1_CHANGE_PROPOSAL.md`](P1_03_02_COORD_V1_CHANGE_PROPOSAL.md); **zero `.c` implementation files created**)
- **Issue Register:** [`P1_03_02_COORD_HEADER_ISSUES.md`](P1_03_02_COORD_HEADER_ISSUES.md) & [`P1_03_02_COORD_V1_EXTERNAL_REVIEW.md`](P1_03_02_COORD_V1_EXTERNAL_REVIEW.md)
- **Baseline HEAD:** `a1c872801c7c220347abdbe14e5d4afb438235e7` (`a1c8728`, `phase1-p1-03-02-prerequisites`)
- **Latest CI:** Run #58 / `51571960885` / `8/8 SUCCESS` — **verifies existing Phase 1 build only; does NOT verify Coordinator implementation (no `.c` files yet and `coord_internal.h` is not yet compiled by CMake targets)**
- **Hard Redlines Preserved:**
  - `ARCX_API_FROZEN = 0`
  - `API APPROVAL = PENDING_APPROVAL`
  - `EXPORT SYMBOLS = 30/30` (`include/arcx/` and `src/libarcx/libarcx.map` untouched)
  - Zero Coordinator `.c` files (`coord_state.c`, `coord_shutdown.c`, `coord_waiter.c` **NOT STARTED**)
  - Zero Backend Manager files (`include/arcx/capability.h`, `src/libarcx/backend/`, `src/libarcx/capability/` **NOT STARTED**)
  - Zero banned APIs (`system()`, `popen()`, `archive_write_disk`, `archive_read_support_format_all()`, `*_program()`, internal `setlocale()`)
  - No self-approval: awaiting independent review before entering Phase 2

---

## 1. TASK-01 — 11-Category Adversarial Header Review Summary

| # | Review Dimension | Verdict | Evidence & Key Changes in Frozen `coord_internal.h` |
|---:|---|---|---|
| 1 | **状态机合法性** | PASS (Frozen) | 8 states (`0u..7u`) allocate all 3 high bits (`31..29`). No unreachable/ambiguous sentinel. Sole-ownership gap closed via `arcx_coord_get_ctrl_snapshot`, `arcx_coord_latch_quarantine_reason`, `arcx_coord_get_quarantine_reason`, `arcx_coord_reset_commit_uninit`, `arcx_coord_reset_commit_quarantine` (`CH-H-01`). |
| 2 | **Control Word 位布局与 CAS** | PASS (v1.1) | `STATE_MASK = 0xE0000000`, `COMMIT_MASK = 0x1FFFFFFF`, `ACTIVE_COMMITS_MAX = 0x1FFFFFFF`. All shifts/masks strictly `uint32_t` (no signed-shift UB on states `4..7`). Verified by **14** `_Static_assert`s in §1 (**23** total in `coord_internal.h`). `ARCX_COORD_PACK` caller range precondition documented (`CH-L-01`). |
| 3 | **Permit 生命周期及归属** | PASS (Frozen) | Option A stack-scoped `arcx_coord_commit_permit`, mandatory `ARCX_COORD_COMMIT_PERMIT_INIT`, 6 pure zeroed `reserved` bytes, Debug-only 8-byte-aligned `debug_thread_uid`. `allow_draining` boolean normalization, Debug `uid == 0u` fail-closed, `owner != c` never clears `active`, clearing strictly after validation & before CAS loop (`CH-M-06`). |
| 4 | **Commit Counter 上溢/下溢** | PASS (Frozen) | `begin_commit` checks `cnt == ARCX_COORD_ACTIVE_COMMITS_MAX` **before** `cnt + 1u` (`ERR_COMMIT_OVERFLOW`). `end_commit` checks `cnt == 0u` or illegal state **before** `cnt - 1u` (`ERR_UNDERFLOW` + `latch_poison(c)`). On `OK`, succeeding `cas_seq` is strictly last memory access to `c` (`CH-M-06`). |
| 5 | **Shutdown / Begin Commit 竞态** | PASS (Frozen) | Internal Option B1 (every mutex/`initialized`/`notify_seq` access requires permit) + `FINALIZING (7u)` exclusive `CAS((DRAINING, 0) -> (FINALIZING, 0))` blocks new `ACTIVE`/`CLEANUP` permits, `latch_poison`, and `try_quarantine`. `remaining_ms` underflow & `CLOCK_ERROR` / `SHUTDOWN_SLEEP_ERROR` / `finish_finalize` CAS failure frozen (`CH-M-02`). |
| 6 | **Reset / Destroy 竞态** | PASS (v1.1) | External Option A join required before `free(c)` or `reset_after_external_join()`. Steps 1–4 verify `c != NULL`, `(DESTROYED, 0)`, both `initialized == 0`, and `!(in_flight_slots == NULL && in_flight_cap != 0)` + `size_t` overflow before clearing `reset_diag`. `R1` clears `in_flight_slots[0..in_flight_cap-1]` **only when `in_flight_cap > 0u`**; `reset_commit_uninit()` clears `quarantine_reason` via `cas_seq` before `(DESTROYED,0)->(UNINIT,0)`; `R3/R5/R6` latch `RESET_REINIT_FAILED` before `CAS((DESTROYED,0)->(QUARANTINED,0))`. |
| 7 | **Poison / Quarantine 不可恢复路径** | PASS (Frozen) | `POISONED (4)` and `QUARANTINED (5)` are terminal (no destroy/reset/free). `lock_or_poison` delegates `SLEEP_FAIL`/`CLOCK_FAIL` policy to callers so Shutdown `CLEANUP` uses `try_quarantine` instead of poisoning (`CH-M-01`). `QUARANTINED` retains uncleaned `zip_gate_waiters` fail-closed on Waiter clock fault (`CH-M-03`). |
| 8 | **Waiter ABA、通知丢失与序列回绕** | PASS (Frozen) | 3 isolated `arcx_plat_atomic_u32` domains (`sf_budget_seq`, `zip_gate_seq`, `drain_seq`), compared strictly with `!=`. Single-scope `unlock -> inc_seq -> end_commit`. `zip_gate_waiters == UINT32_MAX` overflow frozen (`CH-H-04`). `sf_budget_wait_step` input/slice validation & `in_flight_release` stale-epoch no-op frozen (`CH-M-04`, `CH-M-05`). |
| 9 | **锁顺序与死锁** | PASS (Frozen) | Zero condvars, zero blocking mutex locks, zero nesting between `cache_mutex` and `zip_gate_mutex`. `lock_or_poison` enforces domain check (`&c->cache_mutex` or `&c->zip_gate_mutex`) (`CH-H-03`). Fixed Shutdown destroy & Reset init order (`cache_mutex` then `zip_gate_mutex`). `cleanup_waiter:` uses `opt_ctx = NULL` with bounded `5000 ms` cap. |
| 10 | **错误映射** | PASS (Frozen) | Complete private-to-private and private-to-public mapping frozen below (§3.2). `ARCX_COORD_STATUS_BUSY` remains strictly private (never cast to `arcx_error_category` while `include/arcx/types.h` is frozen) (`CH-M-06`). |
| 11 | **测试 Hook 与生产代码边界** | PASS (1 Deferred) | All Coordinator test structs, pause enums, atomic counters, seed descriptors, and getters sit strictly inside `#if defined(ARCX_INTERNAL_TESTS)`. Added optional `seed_slots`/`seed_slot_count` (`CH-L-02`) and hook registration contract (`CH-L-03`). Pre-existing `platform.h:219,225` hooks documented and deferred (`CH-M-07`). |

---

## 2. TASK-02 — Complete State Machine Contract Table

All 8 states encode into bits `31..29` of `coord_ctrl` (`[state:3 | active_commits:29]`). `coord_state.c` is the sole reader and writer of `coord_ctrl` and `quarantine_reason`.

| Current State (`val`, `hex@cnt=0`) | Trigger / Event | Allowed Permit (`begin_commit`) | Accepts New Work? | Allows `CLEANUP`? | Commit Counter Condition | Resource Release / `inc_seq` Condition | Reset / Destroy Condition | Next State on Success | State on Failure | Idempotency |
|---|---|---|---|---|---|---|---|---|---|---|
| **`UNINIT`** (`0`, `0x00000000`) | `init_activate` | None (`ERR_NOT_ACTIVE`) | No | No | `cnt == 0` | Both mutexes `{initialized==1, life==LIVE}` | Destroy N/A (`Shutdown` -> `INVALID_ARG`); Reset -> `ERR_NOT_ACTIVE` (zero diag clear) | `(ACTIVE, 0)` | `(UNINIT, 0)` (`ERR_NOT_ACTIVE`) | Non-idempotent (`ACTIVE` rejects retry) |
| **`UNINIT`** (`0`) | `begin_drain` / `latch_poison` / `try_quarantine` / `begin_finalize` / `publish_gate` | None | No | No | Any | None | None | — | Unchanged (`ERR_NOT_ACTIVE`) | Safe no-op |
| **`ACTIVE`** (`1`, `0x20000000`) | `begin_commit(0 / !=0)` | `ACTIVE` / `CLEANUP` | Yes | Yes | `cnt < 0x1FFFFFFF` | Acquires permit only | None | `(ACTIVE, cnt+1)` | Unchanged (`ERR_COMMIT_OVERFLOW` if max) | Non-idempotent (distinct permits) |
| **`ACTIVE`** (`1`) | `end_commit` | Valid held `ACTIVE`/`CLEANUP` | Yes | Yes | `cnt > 0` | `unlock -> inc_seq -> end_commit`; last CAS = last access to `c` | None | `(ACTIVE, cnt-1)` | `cnt == 0` -> `ERR_UNDERFLOW` + `latch_poison` | Rejects 2nd call (`ERR_INVALID_PERMIT`) |
| **`ACTIVE`** (`1`) | `publish_gate` | N/A (wait-free read) | Yes | Yes | Any | None (private report only) | None | Returns `OK` | — | Pure / idempotent |
| **`ACTIVE`** (`1`) | `begin_drain` | N/A | Transitions out | Yes | Preserves `cnt` | Shutdown winner proceeds to Step 0 | Begins drain | `(DRAINING, cnt)` | CAS retry / per-state error | Concurrent 2nd returns `ERR_DRAINING` (`BUSY`) |
| **`ACTIVE`** (`1`) | `latch_poison` | N/A | No | No | Preserves `cnt` | No unlock on `INDETERMINATE` | Never destroy/reset/free | `cnt==0 ? (POISONED,0) : (POISONING,cnt)` | CAS retry / `ERR_ALREADY_STATE` | Idempotent once poisoned |
| **`DRAINING`** (`2`, `0x40000000`) | `begin_commit(0)` | Rejected (`ERR_DRAINING`) | No | Yes | Any | None | None | `(DRAINING, cnt)` | Unchanged (`ERR_DRAINING`) | Safe reject |
| **`DRAINING`** (`2`) | `begin_commit(!=0)` | `CLEANUP` | No | Yes | `cnt < 0x1FFFFFFF` | Own Rows 4–7 cleanup only | None | `(DRAINING, cnt+1)` | Unchanged (`ERR_COMMIT_OVERFLOW`) | Non-idempotent |
| **`DRAINING`** (`2`) | `end_commit` | Valid held `ACTIVE`/`CLEANUP` | No | Yes | `cnt > 0` | `unlock -> inc_seq -> end_commit` | None | `(DRAINING, cnt-1)` | `cnt == 0` -> `ERR_UNDERFLOW` + `latch_poison` | Rejects 2nd call |
| **`DRAINING`** (`2`) | `try_quarantine` | N/A | No | No | Preserves `cnt` | Reason latched via `CAS(NONE->r)` before CAS | Never destroy/reset/free | `(QUARANTINED, cnt)` | `ERR_ALREADY_STATE` (must re-read) | Idempotent if already `QUARANTINED` |
| **`DRAINING`** (`2`) | `latch_poison` | N/A | No | No | Preserves `cnt` | Legal (`13-SD-O1`); no `try_quarantine` | Never destroy/reset/free | `cnt==0 ? (POISONED,0) : (POISONING,cnt)` | CAS retry / `ERR_ALREADY_STATE` | Idempotent once poisoned |
| **`DRAINING`** (`2`) | `begin_finalize` | N/A | No | Blocked after CAS | `cnt == 0` + Steps 1–2 `== 0` | Sole winner owns native `destroy()` | Enters destroy window | `(FINALIZING, 0)` | Remains `DRAINING` (loop Step 0) or terminal | Exactly 1 winner |
| **`POISONING`** (`3`, `0x60000000`) | `begin_commit(0 / !=0)` | Rejected (`ERR_POISONED`) | No | No | Any | None | Shutdown returns `INTERNAL` (`0` `try_quarantine`, `0` destroy) | `(POISONING, cnt)` | Unchanged (`ERR_POISONED`) | Safe reject |
| **`POISONING`** (`3`) | `end_commit` | Existing held permit only | No | No | `cnt > 0` | Drain only (no new writes; existing CS completes `unlock -> inc_seq -> end_commit`) | Terminal on `cnt == 0` | `cnt==1 ? (POISONED,0) : (POISONING,cnt-1)` | `cnt == 0` -> `ERR_UNDERFLOW` + `latch_poison` | Rejects 2nd call |
| **`POISONING`** (`3`) | `latch_poison` / `try_quarantine` | N/A | No | No | Any | None | Never destroy/reset/free | `(POISONING, cnt)` | `ERR_ALREADY_STATE` | Idempotent (`try_quarantine` must re-read) |
| **`POISONED`** (`4`, `0x80000000`) | Any mutator / `Reset` / `Shutdown` | Rejected (`ERR_POISONED`) | No | No | `cnt == 0` forever | Host memory retained until process exit | **FORBIDDEN:** destroy, reset, free | `(POISONED, 0)` | `ERR_POISONED` / `ERR_ALREADY_STATE` / `INTERNAL` | Strictly terminal & idempotent |
| **`QUARANTINED`** (`5`, `0xA0000000`) | `begin_commit(0 / !=0)` / `Reset` / `Shutdown` | Rejected (`ERR_QUARANTINED`) | No | No | Any | Waiters woken post-quarantine retain count (`Q12`); host memory retained | **FORBIDDEN:** destroy, reset, free | `(QUARANTINED, cnt)` | `ERR_QUARANTINED` / sticky `BUSY` or `INTERNAL` | Strictly terminal & idempotent |
| **`QUARANTINED`** (`5`) | `end_commit` | Existing held permit only | No | No | `cnt > 0` | Existing CS completes (`Q1–Q13`); never un-quarantines | Still forbidden | `(QUARANTINED, cnt-1)` | `cnt == 0` -> `ERR_UNDERFLOW` + `latch_poison` (`ERR_ALREADY_STATE` internally) | Rejects 2nd call |
| **`QUARANTINED`** (`5`) | `latch_poison` / `try_quarantine` | N/A | No | No | Any | None | Still forbidden | `(QUARANTINED, cnt)` | `ERR_ALREADY_STATE` | Strictly terminal & idempotent |
| **`DESTROYED`** (`6`, `0xC0000000`) | `Shutdown` | None (`ERR_NOT_ACTIVE`) | No | No | `cnt == 0` | Already destroyed (`0` extra destroys) | Idempotent no-op | `(DESTROYED, 0)` (`OK`) | — | Idempotent |
| **`DESTROYED`** (`6`) | `reset_after_external_join` (**R1**) | N/A (Option A external join) | No | No | `cnt == 0`, both `init==0`, valid `in_flight_slots` | Zero seqs, counters, `in_flight_slots`, diags; both `life = LIVE` | External join required | `(UNINIT, 0)` (`OK`) | See R2–R7 below | Non-idempotent (`UNINIT` rejects 2nd Reset) |
| **`DESTROYED`** (`6`) | `reset_after_external_join` (**R2, R4**) | N/A (Option A) | No | No | `cnt == 0`, both `init==0` | Clean `-1` init fail, rollback `0`; `rc_*_destroy` preserved | Retryable Reset | `(DESTROYED, 0)` | `ERR_RESET_INIT_FAILED (-10)` | Retryable sequentially |
| **`DESTROYED`** (`6`) | `reset_after_external_join` (**R3, R5, R6**) | N/A (Option A) | No | No | `cnt == 0`, both `init==0` | Live `-2` or rollback `-1`; isolated `primary`/`secondary`/`rollback` diags; `CAS(NONE->RESET_REINIT_FAILED)` before CAS | Becomes terminal | `(QUARANTINED, 0)` | `ERR_RESET_QUARANTINED (-11)` | Transitions to terminal |
| **`DESTROYED`** (`6`) | `reset_after_external_join` (**R7**) | N/A | No | No | `cnt != 0` or any `init != 0` or invalid slots | **ZERO** writes / **ZERO** `reset_diag` clear | Rejected | `(DESTROYED, 0)` | `ERR_NOT_ACTIVE (-4)` | Pure / safe reject |
| **`FINALIZING`** (`7`, `0xE0000000`) | `begin_commit(0 / !=0)` / `Shutdown` / `Reset` | Rejected (`ERR_NOT_ACTIVE`) | No | No | `cnt == 0` | Exclusive native `destroy()` owner only | `Shutdown` -> `BUSY`; `Reset` -> `ERR_NOT_ACTIVE` | `(FINALIZING, 0)` | Unchanged | Safe reject |
| **`FINALIZING`** (`7`) | `latch_poison` / `try_quarantine` | N/A | No | No | `cnt == 0` | Cannot overwrite `FINALIZING` | Exclusive window preserved | `(FINALIZING, 0)` | `ERR_ALREADY_STATE` | Idempotent reject |
| **`FINALIZING`** (`7`) | `finish_finalize(1)` | N/A | No | No | `cnt == 0` | Both `destroy() == 0`, both `life = DESTROYED (init=0)` before CAS | Option A join required for `free(c)`/`Reset` | `(DESTROYED, 0)` (`OK`) | Unexpected CAS fail: fail-closed `INTERNAL`, no blind store, no `free(c)` | Single transition |
| **`FINALIZING`** (`7`) | `finish_finalize(0)` | N/A | No | No | `cnt == 0` | Stop on first destroy error; write `rc_*_destroy`, `PARTIAL_DESTROY_FAILED`, per-lock `life` **before** CAS | Terminal (no retry, no re-init, no free) | `(QUARANTINED, 0)` | Unexpected CAS fail: fail-closed `INTERNAL`, no blind store, no `free(c)` | Single transition |

---

## 3. TASK-03 — Frozen Internal Interface Contract (`coord_internal.h` v1.1)

### 3.1 Frozen Layering & File Ownership
- **Header:** [`src/libarcx/coord/coord_internal.h`](src/libarcx/coord/coord_internal.h) (frozen v1.1 — phases 2–4 MUST NOT alter without re-review).
- **Layer 1 (`coord_state.c` — Phase 2):**
  - Sole reader/writer of `coord_ctrl` and `quarantine_reason`: `arcx_coord_get_ctrl_snapshot`, `arcx_coord_latch_quarantine_reason`, `arcx_coord_get_quarantine_reason`, `arcx_coord_permit_validate`, `arcx_coord_init_activate`, `arcx_coord_begin_commit`, `arcx_coord_end_commit`, `arcx_coord_latch_poison`, `arcx_coord_publish_gate`, `arcx_coord_begin_drain`, `arcx_coord_try_quarantine`, `arcx_coord_begin_finalize`, `arcx_coord_finish_finalize`, `arcx_coord_reset_commit_uninit`, `arcx_coord_reset_commit_quarantine`, `arcx_coord_mutex_lock_or_poison`.
- **Layer 2a (`coord_shutdown.c` — Phase 3):**
  - `arcx_coord_shutdown`, `arcx_coord_reset_after_external_join`.
- **Layer 2b (`coord_waiter.c` — Phase 4):**
  - `arcx_coord_zip_gate_acquire`, `arcx_coord_zip_gate_release`, `arcx_coord_sf_budget_wait_step`, `arcx_coord_in_flight_release`, `arcx_coord_budget_try_reserve`, `arcx_coord_budget_release`.

### 3.2 Error Mapping Contract (Private -> Private -> Public)

| Private Enum / Condition | `arcx_coord_status` | Public `arcx_error_category` (`include/arcx/types.h`) | Notes |
|---|---|---|---|
| `OK` / `DESTROYED` repeated `Shutdown` | `ARCX_COORD_STATUS_OK (0)` | `ARCX_ERR_NONE (0)` | `publish_gate == ACTIVE` delivers report |
| `INVALID_ARG` (`c == NULL`, `slice_ms > 5`, `max_wait_ms > 60000`, `UNINIT` `Shutdown`) | `ARCX_COORD_STATUS_INVALID_ARG (-1)` | `ARCX_ERR_INVALID_ARGUMENT (2)` | Zero state mutation |
| `DRAINING` / `FINALIZING` concurrent `Shutdown`, `SHUTDOWN_TIMEOUT`, terminal POSIX `EBUSY` destroy fail | `ARCX_COORD_STATUS_BUSY (-2)` | **PENDING API APPROVAL** (design-doc `ARCX_ERR_BUSY`; **NEVER** cast `-2` as `arcx_error_category`) | Private only; `include/arcx/types.h` untouched |
| `LOCK_ERR_CANCELLED` / `context_check_checkpoint == CANCELLED` | `ARCX_COORD_STATUS_CANCELLED (-3)` | `ARCX_ERR_CANCELLED (11)` | Strictly beats deadline and clock fault (`T-CTX-10`) |
| `LOCK_ERR_DEADLINE`, `zip_gate_waiters == UINT32_MAX`, `budget > 16 MiB`, `budget` overflow, `BUSY_TIMEOUT` (non-Shutdown) | `ARCX_COORD_STATUS_RESOURCE_LIMIT (-4)` | `ARCX_ERR_RESOURCE_LIMIT (7)` | Pool-full (`active + bytes > 32 MiB`) returns `OK` + `*out_acquired = 0` |
| `ARCX_COORD_CTRL_ERR_RESET_INIT_FAILED (-10)` (Reset `R2/R4`) | N/A (returns `arcx_coord_ctrl_status` directly) | Retryable `DESTROYED` (internal Option A Reset only) | `rc_*_destroy` preserved; caller may retry `reset_after_external_join()` sequentially |
| `ARCX_COORD_LOCK_ERR_CTX_START_MISSING (-11)` (`CTX-C1` caller bug) | `ARCX_COORD_STATUS_INTERNAL (-5)` | `ARCX_ERR_INTERNAL (70)` | **NO `latch_poison()`**; distinct from real OS `CLOCK_FAIL (-10)` |
| `POISONING`/`POISONED`, `TRYLOCK_FAIL`, `SLEEP_FAIL`, `CLOCK_ERROR`, `SHUTDOWN_SLEEP_ERROR`, `RESET_REINIT_FAILED (-11)`, non-`EBUSY` destroy fail, unexpected `finish_finalize` CAS fail, `DRAINING` exiting Waiter, `zip_gate_busy != 1u` corruption, budget underflow, `in_flight` invariant/count corruption | `ARCX_COORD_STATUS_INTERNAL (-5)` | `ARCX_ERR_INTERNAL (70)` | Fail-closed |

### 3.3 Core Subsystem Contracts Summary
- **Permit & Begin/End Commit:** `ARCX_COORD_COMMIT_PERMIT_INIT` required; `owner != c` never clears `active`; Debug checks non-zero `arcx_plat_current_thread_uid()`; clearing happens strictly after validation and before `cas_seq` loop; `OK` leaves `cas_seq` as last memory access to `c`; `ERR_UNDERFLOW` latches poison and preserves `*out_post_state`.
- **Shutdown & Reset:** Fixed destroy order (`cache_mutex` then `zip_gate_mutex`), stop on first error; `elapsed_ms >= 5000` short-circuits before `lock_or_poison`; Option A Reset verifies all 4 preconditions before clearing `reset_diag`, clears `in_flight_slots[0..in_flight_cap-1]` on `R1`, preserves all 3 error slots independently, and transitions `R3/R5/R6` via `arcx_coord_reset_commit_quarantine()`.
- **Waiter / Gate / BudgetPool:** `zip_gate_acquire` guards `UINT32_MAX`, clamps `rem_ms <= min(lock_max_wait_ms, 5000u)`, enforces `CTX-C1`, bypasses `cleanup_waiter:` on real clock fault while `registered == 1`, and uses `opt_ctx = NULL` / `5000 ms` in `cleanup_waiter:`. `zip_gate_release` rejects double release. `in_flight_release` treats missing/stale-epoch slot as no-op and flags `cache_key_hash` as placeholder (full digest required in `8.4` BM). `budget_try_reserve` / `budget_release` enforce `16 MiB` / `32 MiB` / overflow / underflow guards.
- **Test Hooks (`#if defined(ARCX_INTERNAL_TESTS)`):** 16 deterministic pause points, role/phase-aware mutex fault hook, destroy-order hook (Order 2 symmetry only), `ARCX_THREAD_LOCAL` clock hook, `seed_state` (with optional `seed_slots`/`seed_slot_count`), 25 race-free atomic counters, and single-threaded setup/teardown registration contract.

---

## 4. Phase 2–4 Implementation & Test Handoff (`PLANNED`)

Per `CH-L-04`, the following 7 edge scenarios MUST be covered in subsequent test phases (all currently **`PLANNED`**):
1. **Phase 2 (`test_coord_state.c`):** `lock_or_poison` returning `ERR_NOT_ACTIVE` to an `ACTIVE`-permit caller when `DRAINING` occurs mid-backoff; Debug `uid == 0` guard; `m` outside `{cache_mutex, zip_gate_mutex}` rejection; `SLEEP_FAIL`/`CLOCK_FAIL` returning without calling `latch_poison`.
2. **Phase 3 (`test_coord_shutdown.c`):** `Shutdown` `CLOCK_ERROR` between Steps 1/2; `remaining_ms == 0` (`elapsed_ms >= 5000`); `SHUTDOWN_SLEEP_ERROR -> INTERNAL`; `finish_finalize(1)` unexpected CAS failure fail-closed; Reset `R1` clearing `in_flight_slots` & rejecting `in_flight_slots == NULL && in_flight_cap != 0`.
3. **Phase 4 (`test_coord_waiter.c`, `test_coord_zip_gate.c`, `test_coord_budget.c`):** `zip_gate_waiters == UINT32_MAX` overflow; `unlock() != 0` inside both `pred == true` and `cleanup_waiter:`; Waiter real clock fault bypassing `cleanup_waiter:`; `zip_gate_release` double release; `in_flight_release` stale-epoch no-op & `in_flight_count == 0` corruption; `BudgetPool` `16 MiB` / `32 MiB` / `uint64_t` overflow & underflow.

### Standardized Phase 2–4 CTest File Layout (All `PLANNED`)
- `tests/unit/test_coord_state.c` (Phase 2 — `coord_state.c`)
- `tests/unit/test_coord_shutdown.c` (Phase 3 — `coord_shutdown.c`)
- `tests/unit/test_coord_waiter.c` (Phase 4 — `coord_waiter.c` waiter & SF stale-epoch)
- `tests/unit/test_coord_zip_gate.c` (Phase 4 — ZIP gate overflow / double release / unlock faults)
- `tests/unit/test_coord_budget.c` (Phase 4 — BudgetPool 16/32 MiB caps / overflow / underflow)

---

## 5. Independent Review Gate

Phase 1 deliverable is **complete and waiting for independent review**. Per task discipline, **Phase 2 (`coord_state.c`) MUST NOT start until independent review approves this frozen contract.**
