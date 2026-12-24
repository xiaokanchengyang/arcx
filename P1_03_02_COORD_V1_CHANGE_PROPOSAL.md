# ARCX P1-03-02 Coordinator `coord_internal.h` v1.0 -> v1.1 Change Proposal

- **Baseline Commit:** `a1c872801c7c220347abdbe14e5d4afb438235e7` (`phase1-p1-03-02-prerequisites`, CI Run #58 / `51571960885` / `8/8 SUCCESS` — Phase 1 CI only)
- **Source Review:** [`P1_03_02_COORD_V1_EXTERNAL_REVIEW.md`](P1_03_02_COORD_V1_EXTERNAL_REVIEW.md) (`CHANGES_REQUIRED`: `0 Critical / 5 High / 9 Medium / 5 Low`)
- **Modified Code File (Sole Header):** [`src/libarcx/coord/coord_internal.h`](src/libarcx/coord/coord_internal.h) (Candidate v1.1 Freeze; **zero `.c` files**, **zero `platform.h` edits**, **zero `include/arcx/` edits**, **`ARCX_API_FROZEN = 0`**, **`30/30` exports**)
- **Status:** `SUBMITTED_FOR_AGENT_D_RE_REVIEW`

---

## Complete Finding Disposition Matrix

### High (`5/5` FIXED)

| ID | Status | v1.1 Resolution in `coord_internal.h` (and Design Docs) |
|---|---|---|
| **`V1E-H-01`** | **FIXED** | `arcx_coord_reset_commit_uninit()` verifies `(DESTROYED, 0)` first, clears `quarantine_reason` to `ARCX_COORD_QREASON_NONE` via a `cas_seq` loop inside `coord_state.c`, then executes `CAS((DESTROYED, 0) -> (UNINIT, 0))`. Keeps `coord_state.c` sole reader/writer of both `coord_ctrl` and `quarantine_reason`; `end_commit` post-CAS ban untouched. |
| **`V1E-H-02`** | **FIXED** | Added `ARCX_COORD_LOCK_ERR_CTX_START_MISSING = -11` to `arcx_coord_lock_status`. `arcx_coord_mutex_lock_or_poison()` enforces cancel check (`T-CTX-10`) first, then `CTX-C1` returning `-11` (**no `latch_poison`**), reserving `ARCX_COORD_LOCK_ERR_CLOCK_FAIL (-10)` strictly for real OS clock faults (`now == 0 || now < start`). |
| **`V1E-H-03`** | **FIXED** | `arcx_coord_budget_try_reserve(bytes == 0)` now enforces `opt_ctx` cancel -> `CTX-C1` -> deadline -> real clock fault AND acquires/releases a transient `ACTIVE` permit via `begin_commit(0)` / `end_commit()` (rejecting all non-`ACTIVE` states without locking `cache_mutex`). Non-zero path specifies `ARCX_COORD_LOCK_MAX_WAIT_MS`, `BUSY_TIMEOUT`/`DEADLINE -> RESOURCE_LIMIT`, `SLEEP_FAIL`/`CLOCK_FAIL -> latch_poison` before `end_commit`, and `unlock != 0 -> *out_acquired = 0`, `latch_poison`, `end_commit`, `INTERNAL`. |
| **`V1E-H-04`** | **FIXED** | `arcx_coord_in_flight_release()` checks `(in_flight_slots == NULL && in_flight_cap > 0u)` and `(in_flight_cap == 0u && in_flight_count > 0u)` before iterating (`unlock -> latch_poison -> end_commit -> INTERNAL`), treats `(cap == 0 && count == 0)` as no-op `OK`, clears only the **first** match (`break;`), guards `in_flight_count == 0u` corruption, and forbids retrying `unlock != 0`. |
| **`V1E-H-05`** | **FIXED** | Kept `platform.h` untouched (`8.1` stable). Documented in `arcx_coord_test_counters_atomic` that ALL concurrent updates (incl. `last_*_rc_bits` and counter resets) MUST use `cas_seq` loops (never `atomic_init` on published objects), negative `int32_t <-> uint32_t` bit round-trips MUST use `memcpy`, and `test_cnt` is preserved across Reset `R1`. |

### Medium (`8/9` FIXED, `1/9` Explicitly Deferred)

| ID | Status | v1.1 Resolution |
|---|---|---|
| **`V1E-M-01`** | **FIXED** | `reset_commit_quarantine()` validates `c != NULL`, `reason` in `1..5`, and `(DESTROYED, 0)` **before** any write; preserves first non-`NONE` reason (write-once); executes `CAS((DESTROYED, 0) -> (QUARANTINED, 0))` fail-closed. |
| **`V1E-M-02`** | **FIXED** | `reset_after_external_join()` clears `in_flight_slots` **only when `in_flight_cap > 0u`** (zero `memset(NULL, 0, 0)` UB), checks `size_t` multiplication overflow, defines exact Step 2–4 error codes, `R2–R6` TLS diag snapshot / rollback `capture_os_error` / `R6` Policy 1, `test_cnt` preservation on `R1`, and fail-closed `reset_commit_uninit()` failure. |
| **`V1E-M-03`** | **FIXED** | `zip_gate_acquire()` checks cancel before `CTX-C1`, captures `local_start_ns` when `start_ns == 0 && lock_max_wait_ms > 0`, clamps initial & retry `rem_ms` to `min(lock_max_wait_ms, 5000u)`, short-circuits without underflow when `elapsed_ms >= cap_ms`, replaces `assert(waiters > 0)` with runtime fail-closed check (survives `-DNDEBUG`), adds full `map_lock_rc` table, and handles `ERR_COMMIT_OVERFLOW` & `get_limits()` failure. |
| **`V1E-M-04`** | **FIXED** | Post-`trylock` `unlock != 0` in `lock_or_poison()` does not retry unlock, calls `latch_poison()`, and returns `ARCX_COORD_LOCK_ERR_TRYLOCK_FAIL` (never masks as `ERR_NOT_ACTIVE`). `max_wait_ms == 0` skips `monotonic_now_ns()`. `ERR_NOT_ACTIVE` collapse documented. |
| **`V1E-M-05`** | **FIXED** | `arcx_coord_shutdown()` and `finish_finalize()` docblocks mirror full §5.4.2 rules (`UNINIT`, `DESTROYED`, sticky `QUARANTINED` incl. `QREASON_NONE -> INTERNAL`, Step-4 `life`/`initialized`/`rc_*_destroy` capture, `PARTIAL_DESTROY_FAILED` precondition before `finish_finalize(0)`, CAS failure fail-closed). |
| **`V1E-M-06`** | **FIXED** | `arcx_coord_pause_fn` takes non-`const struct arcx_backend_coordinator *c` (matching atomic getters without `-Wcast-qual` casts; verified by `CHECK_PAUSE_CALL` compile test under GCC & Clang). |
| **`V1E-M-07`** | **FIXED** | Synced `8.3_COORDINATOR_READINESS.md`, `P1_03_02_COORD_HEADER_REVIEW.md`, `P1_03_02_COORD_HEADER_ISSUES.md`, and added v1.1 delta note to `P1_03_02_PLATFORM_SYNC_DESIGN.md`. |
| **`V1E-M-08`** | **FIXED** | `zip_gate_release` checks `zip_gate_busy != 1u`; `zip_gate_release` / `in_flight_release` / `budget_release` call `latch_poison` before `end_commit` on `SLEEP_FAIL`/`CLOCK_FAIL`; `sf_budget_wait_step` zeroes `*out_seq_changed = 0` on entry and maps all post-sleep `begin_commit(0)` errors to `INTERNAL`. |
| **`V1E-M-09`** | **DEFERRED** | Pre-existing `platform.h:219,225` hooks remain tracked as `CH-M-07` (outside v1.1 scope; hidden from `30/30` shared exports). TLS `thread_clock_hook` vs process-global `monotonic_hook` precedence explicitly documented in `coord_internal.h` §11. |

### Low (`4/5` Resolved, `1/5` Pending User Windows Run)

| ID | Status | v1.1 Resolution |
|---|---|---|
| **`V1E-L-01`** | **FIXED** | Debug `permit_validate` requires `permit->debug_thread_uid != 0u && uid != 0u && permit->debug_thread_uid == uid`. |
| **`V1E-L-02`** | **FIXED** | Documented `seed_state_for_test` bounds check, tail zero-fill, and `set_mutex_flags` warning in `coord_internal.h` §11. |
| **`V1E-L-03`** | **FIXED** | Fixed `_Static_assert` count in `P1_03_02_COORD_HEADER_REVIEW.md` (`14` in §1, `23` total — verified via `grep`). |
| **`V1E-L-04`** | **DEFERRED (8.4 BM)** | `in_flight_acquire` / `register` intentionally deferred to `8.4` Backend Manager re-freeze (explicit note added in `coord_internal.h` §10). |
| **`V1E-L-05`** | **PARTIAL / PENDING WIN** | Linux GCC `16.2.1` + Clang `23.1.7` direct `ARCX_COORD_COMMIT_PERMIT_INIT` instantiation with `-Wmissing-field-initializers -Werror` = **PASS (10/10)**; Windows x64 MSVC / `clang-cl` = **`PENDING_USER_WINDOWS_TEST`**; Windows ARM64 = **`NOT_RUN`**. |

## Verification Gate
- **Linux GCC `16.2.1` & Clang `23.1.7`:** 10/10 PASS (Debug/Release × PROD/`ARCX_INTERNAL_TESTS` + `CHECK_PAUSE_CALL`, zero warnings with `-Wmissing-field-initializers -Wcast-qual -Werror`).
- **Next:** Brand-new read-only **Agent D** independent re-review (`P1_03_02_COORD_V11_REVIEW.md`) before re-freezing v1.1.
