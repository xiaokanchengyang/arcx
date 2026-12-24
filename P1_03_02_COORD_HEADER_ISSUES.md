# ARCX P1-03-02 Coordinator Header Issue Register (`coord_internal.h`)

- **Review Target:** [`src/libarcx/coord/coord_internal.h`](src/libarcx/coord/coord_internal.h)
- **Baseline HEAD:** `a1c872801c7c220347abdbe14e5d4afb438235e7` (`a1c8728`, `phase1-p1-03-02-prerequisites`)
- **Latest CI:** Run #58 / `51571960885` / `8/8 SUCCESS` @ `a1c8728` — **verifies existing Phase 1 build only; does NOT verify Coordinator implementation (zero `.c` files yet)**
- **v1.1 Status:** Candidate v1.1 fixes applied per [`P1_03_02_COORD_V1_CHANGE_PROPOSAL.md`](P1_03_02_COORD_V1_CHANGE_PROPOSAL.md) (`V1E-H-01..05` FIXED, `V1E-M-01..08` FIXED, `V1E-M-09`/`CH-M-07` DEFERRED, `V1E-L-01..03` FIXED, `V1E-L-04` DEFERRED to 8.4 BM, `V1E-L-05` Linux PASS / Win `PENDING_USER_WINDOWS_TEST`); awaiting **Agent D** re-review (`P1_03_02_COORD_V11_REVIEW.md`).
- **Phase 1 Status:** `FROZEN_FOR_INDEPENDENT_REVIEW` (zero `.c` files added; public API untouched; `ARCX_API_FROZEN = 0`; `EXPORT SYMBOLS = 30/30`)
- **Summary Counts:**
  - **Critical:** `0` open / `0` total
  - **High:** `0` open / `5` total (`5` fixed in Phase 1 freeze)
  - **Medium:** `1` tracked deferred (`CH-M-07`, pre-existing in `platform.h`) / `7` total (`6` fixed in Phase 1 freeze, `1` explicit defer decision)
  - **Low:** `1` carried forward to Phases 2–4 test plans (`CH-L-04`) / `4` total (`3` fixed in Phase 1 freeze, `1` explicit handoff)

---

## High Issues (ALL Fixed — `0` Open)

### `CH-H-01` — `coord_ctrl` and `quarantine_reason` Sole-Ownership Gap
- **Severity:** High
- **Category:** State Machine / Atomic Ownership / Layering
- **Original Evidence:** Draft `coord_internal.h:489` declared `coord_state.c` sole owner of `coord_ctrl` transitions, yet `coord_shutdown.c` lacked helper prototypes to:
  1. read decoded `(state, commits)` after `begin_drain()` returned `ERR_NOT_ACTIVE` or `try_quarantine()` returned `ERR_ALREADY_STATE`;
  2. write/read `quarantine_reason` via write-once `CAS(NONE -> reason)`;
  3. commit Option A Reset `R1` (`(DESTROYED, 0) -> (UNINIT, 0)`) and `R3/R5/R6` (`(DESTROYED, 0) -> (QUARANTINED, 0)`).
- **Risk:** `coord_shutdown.c` would either touch `c->coord_ctrl` directly (breaking sole-ownership and `T-SYNC-12` banned-token rules) or duplicate CAS/reason-ordering logic.
- **Resolution (Fixed):** Added 5 private Layer 1 prototypes in `coord_internal.h` §8:
  - `arcx_coord_get_ctrl_snapshot(c, &out_state, &out_commits)`
  - `arcx_coord_latch_quarantine_reason(c, reason)`
  - `arcx_coord_get_quarantine_reason(c)`
  - `arcx_coord_reset_commit_uninit(c)`
  - `arcx_coord_reset_commit_quarantine(c, reason)`
- **Verification:** Header syntax-checked under GCC/Clang `-std=c11 -Wall -Wextra -Wpedantic -Wcast-qual -Wconversion -Wsign-conversion -Werror`; static audit rule updated in `P1_03_02_COORD_HEADER_REVIEW.md`.

### `CH-H-02` — Incomplete Option A Reset `R1` Slot Clearing & `R3/R5/R6` Transition Contract
- **Severity:** High
- **Category:** Reset / Destroy Race & Invariant Preservation
- **Original Evidence:** Draft `coord_internal.h:608-616` only noted Reset Steps 1–4 (`c != NULL`, `coord_ctrl == (DESTROYED, 0)`, both `initialized == 0`) without specifying:
  - `R1` clearing `in_flight_slots[0..in_flight_cap-1]` (preserving pointer and `in_flight_cap`);
  - failing closed when `in_flight_slots == NULL && in_flight_cap != 0`;
  - writing `quarantine_reason = ARCX_COORD_QREASON_RESET_REINIT_FAILED` via `CAS(NONE -> reason)` strictly before `CAS((DESTROYED, 0) -> (QUARANTINED, 0))` for `R3/R5/R6` (never calling `try_quarantine()`, which only accepts `DRAINING`).
- **Risk:** Stale Single-Flight slot entries surviving `R1`, NULL dereference on malformed `in_flight_slots`, or `QUARANTINED` lacking its reason / failing `try_quarantine()`.
- **Resolution (Fixed):** Updated `arcx_coord_reset_after_external_join()` contract in `coord_internal.h` §9 and added `arcx_coord_reset_commit_uninit()` / `arcx_coord_reset_commit_quarantine()` in §8.

### `CH-H-03` — `arcx_coord_mutex_lock_or_poison()` Missing `ctx_start_ns` (`CTX-C1`) & Mutex Domain Check
- **Severity:** High
- **Category:** Cancel / Deadline Enforcement / Lock Safety
- **Original Evidence:** Draft `coord_internal.h:587-593` accepted `const arcx_context *opt_ctx` and `uint32_t max_wait_ms` with no `ctx_start_ns` parameter. Because `arcx_context_check_checkpoint()` (`include/arcx/context.h:129-142`) skips deadline enforcement when `start_ns == 0`, `coord_state.c` could not enforce `CTX-C1` (fail-closed when `max_elapsed_ms > 0` and caller omits `start_ns`). Also omitted domain validation of `m`.
- **Risk:** Silent deadline bypass under `opt_ctx->limits.max_elapsed_ms > 0`, or locking an unrelated mutex under a Coordinator permit.
- **Resolution (Fixed; refined in v1.1 `V1E-H-02`):** Updated `arcx_coord_mutex_lock_or_poison()` signature in `coord_internal.h` §8 to take `uint64_t ctx_start_ns` (explicitly separated from local `max_wait_ms` lock budget) and require `m == &c->cache_mutex || m == &c->zip_gate_mutex` (else `ARCX_COORD_LOCK_ERR_INVALID_ARG`). In v1.1, `CTX-C1` maps to distinct **`ARCX_COORD_LOCK_ERR_CTX_START_MISSING (-11)`** (NO `latch_poison`), reserving `ARCX_COORD_LOCK_ERR_CLOCK_FAIL (-10)` exclusively for real OS clock faults; cancel precedence (`T-CTX-10`) runs first.

### `CH-H-04` — Unspecified `zip_gate_waiters == UINT32_MAX` Overflow Contract
- **Severity:** High
- **Category:** Counter Overflow / Gate Cleanup
- **Original Evidence:** Draft `coord_internal.h:627` said only "Guards `zip_gate_waiters` against `UINT32_MAX` overflow" with no exact return code, `registered` invariant, or `unlock` failure path.
- **Risk:** Divergent implementations returning wrong error codes, setting `registered = 1` without incrementing, or leaking permit/lock on overflow.
- **Resolution (Fixed):** Frozen contract in `arcx_coord_zip_gate_acquire()` (`coord_internal.h` §10): check `c->zip_gate_waiters == UINT32_MAX` before `++` while `registered == 0`; leave count unchanged, unlock (`unlock != 0 -> latch_poison + INTERNAL`), `end_commit`, return `ARCX_COORD_STATUS_RESOURCE_LIMIT` (does not enter `cleanup_waiter:`).

### `CH-H-05` — Missing `BudgetPool` Reserve Prototype & Overflow / Underflow Guards
- **Severity:** High
- **Category:** Budget Accounting / Integer Overflow & Underflow
- **Original Evidence:** Draft `coord_internal.h:671-679` declared `arcx_coord_budget_release()` with no `bytes == 0` / `bytes > active_probe_budget_bytes` underflow contract, and declared no reserve prototype to enforce the `16 MiB` single cap, `32 MiB` global cap, or `uint64_t` addition overflow check.
- **Risk:** `uint64_t` wraparound bypassing the `32 MiB` cooperative budget pool or corrupting Shutdown Step 1 quiescence (`active_probe_budget_bytes != 0`).
- **Resolution (Fixed):** Added `arcx_coord_budget_try_reserve(c, bytes, opt_ctx, ctx_start_ns, out_acquired)` with single-cap, overflow (`bytes > UINT64_MAX - active`), and global-cap (`*out_acquired = 0, OK` so callers wait rather than mis-marking `REJECTED_RESOURCE_LIMIT`) contracts; updated `arcx_coord_budget_release()` with `bytes == 0` no-op and `bytes > active` fail-closed (`unlock -> latch_poison -> end_commit -> INTERNAL`) contract.

---

## Medium Issues (`6` Fixed, `1` Explicit Deferral)

| ID | Status | Summary | Resolution / Decision |
|---|---|---|---|
| `CH-M-01` | **FIXED** | `lock_or_poison()` `SLEEP_FAIL` / `CLOCK_FAIL` policy conflict between worker paths (`latch_poison`) and Shutdown Step 1/2 (`try_quarantine`). | `lock_or_poison()` calls `latch_poison()` internally **only** on `TRYLOCK_FAIL`. On `SLEEP_FAIL` / `CLOCK_FAIL`, it returns without poisoning so workers call `latch_poison()` and Shutdown Step 1/2 calls `latch_quarantine_reason()` + `try_quarantine()`. |
| `CH-M-02` | **FIXED** | `arcx_coord_shutdown()` omitted explicit rules for `c == NULL`, `CLOCK_ERROR` between Steps 0/1/2, `elapsed_ms >= 5000` (`remaining_ms` underflow / passing `0`), `SHUTDOWN_SLEEP_ERROR -> INTERNAL` (not `BUSY`, not `latch_poison`), and unexpected `finish_finalize(0/1)` CAS failure. | Frozen verbatim in `coord_internal.h` §9 docblock. |
| `CH-M-03` | **FIXED** | `arcx_coord_zip_gate_acquire()` omitted `lock_max_wait_ms > ARCX_PLAT_WAIT_MAX_MS` rejection, `rem_ms` clamping (`<= min(lock_max_wait_ms, 5000u)`), `CTX-C1` vs OS clock fault distinction, Waiter clock-fault bypass of `cleanup_waiter:`, and `unlock() != 0` inside both `pred == true` and `cleanup_waiter:`. | Frozen verbatim in `coord_internal.h` §10 docblock. |
| `CH-M-04` | **FIXED** | `arcx_coord_in_flight_release()` omitted stale-epoch/not-found no-op contract, `in_flight_count == 0` corruption guard, and explicit warning that `cache_key_hash` alone cannot be used for equality in `8.4` Backend Manager. | Frozen verbatim in `coord_internal.h` §10 docblock. |
| `CH-M-05` | **FIXED** | `arcx_coord_zip_gate_release()` and `arcx_coord_sf_budget_wait_step()` omitted `c == NULL`, `out_seq_changed == NULL`, `slice_ms > 5u`, and `zip_gate_busy != 1u` (double release / corruption) contracts. | Frozen verbatim in `coord_internal.h` §10 docblock (v1.1 tightened `== 0` to `!= 1u`). |
| `CH-M-06` | **FIXED** | `begin_commit()` / `end_commit()` / `publish_gate()` needed exact edge clarifications (`allow_draining` boolean normalization, Debug `thread_uid == 0u` fail-closed, `*out_post_state` untouched on error, `ERR_UNDERFLOW` calls `latch_poison` while `OK` guarantees `cas_seq` is last access to `c`, full 8-state table for `publish_gate`, private `ARCX_COORD_STATUS_BUSY` non-cast rule). | Frozen verbatim in `coord_internal.h` §2 and §8 docblocks. |
| `CH-M-07` | **DEFERRED (TRACKED)** | Pre-existing `src/libarcx/platform/platform.h:219,225` test hooks (`arcx_plat_set_monotonic_hook_for_test`, `arcx_plat_set_random_hook_for_test`) are declared outside `#if defined(ARCX_INTERNAL_TESTS)`. | **Decision: DEFER.** Not introduced by `coord_internal.h`; symbols are hidden from shared library exports (`30/30` via `libarcx.map` and `C_VISIBILITY_PRESET hidden`). Modifying `platform.h` is outside Phase 1 scope and should be tracked in a dedicated `platform.h` hygiene cleanup after Coordinator acceptance (requires re-running `8.1` tests). |

---

## Low Issues (`3` Fixed, `1` Phase 2–4 Test Plan Handoff)

| ID | Status | Summary | Resolution / Decision |
|---|---|---|---|
| `CH-L-01` | **FIXED** | `ARCX_COORD_PACK(st, cnt)` masks out-of-range inputs silently rather than asserting. | Added explicit caller precondition comment above `ARCX_COORD_PACK` in `coord_internal.h` §1. |
| `CH-L-02` | **FIXED** | `arcx_coord_seed_state` lacked optional `in_flight_slots` seeding to keep `in_flight_count` aligned with actual slot entries during deterministic setup. | Added `seed_slot_count` and nullable `const arcx_coord_in_flight_slot *seed_slots` inside `#if defined(ARCX_INTERNAL_TESTS)` in `coord_internal.h` §6. |
| `CH-L-03` | **FIXED** | Test hook thread-safety (single-threaded setup/teardown for global hooks; TLS for `thread_clock` hook) was implied rather than stated in `coord_internal.h`. | Added explicit hook registration contract comment above `arcx_coord_set_pause_hook_for_test()` in `coord_internal.h` §11. |
| `CH-L-04` | **HANDOFF (PLANNED)** | Ensure Phases 2–4 test suites explicitly cover all 7 edge gaps identified during readiness review: (1) `zip_gate_waiters` overflow, (2) `BudgetPool` `16/32 MiB` & overflow/underflow, (3) SF stale-epoch deletion no-op, (4) `finish_finalize(1)` unexpected CAS failure, (5) Shutdown `CLOCK_ERROR` between Steps 1/2 + `remaining_ms == 0` + `SHUTDOWN_SLEEP_ERROR -> INTERNAL`, (6) `unlock() != 0` inside `cleanup_waiter:` & `pred == true`, (7) `lock_or_poison` `ERR_NOT_ACTIVE` on `ACTIVE`-permit caller mid-backoff & Waiter clock fault bypassing `cleanup_waiter:`. | Mapped into Phases 2–4 test responsibilities in `P1_03_02_COORD_HEADER_REVIEW.md` §4. All remain **`PLANNED`**. |
