# ARCX P1-03-02 `coord_internal.h` v1.1 Independent Adversarial Re-Review

- **Document:** `P1_03_02_COORD_V11_REVIEW.md`
- **Reviewer:** Agent D (independent, read-only technical reviewer; Round-2 re-review)
- **Review Type:** Internal Independent-Agent Adversarial Review (**NOT** human/external final sign-off)
- **Target Header:** [`src/libarcx/coord/coord_internal.h`](src/libarcx/coord/coord_internal.h) (v1.1 Freeze; zero `.c` implementation files exist)
- **Baseline HEAD:** `a1c872801c7c220347abdbe14e5d4afb438235e7` (`phase1-p1-03-02-prerequisites`)
- **Cross-Checked Files:** `P1_03_02_COORD_V1_EXTERNAL_REVIEW.md`, `P1_03_02_COORD_V1_CHANGE_PROPOSAL.md`, `P1_03_02_COORD_HEADER_REVIEW.md`, `P1_03_02_COORD_HEADER_ISSUES.md`, `P1_03_02_COORD_HEADER_COMPILE_REPORT.md`, `8.3_COORDINATOR_READINESS.md`, `P1_03_02_PLATFORM_SYNC_DESIGN.md`, `src/libarcx/platform/platform.h`, `include/arcx/context.h`, `include/arcx/types.h`, `src/libarcx/libarcx.map` (30/30 exports)
- **Independent Read-Only Checks Executed:**
  - GCC `16.2.1` & Clang `23.1.7` strict C11 (`-Wall -Wextra -Wpedantic -Wcast-qual -Wconversion -Wsign-conversion -Wstrict-prototypes -Wshadow -Wmissing-field-initializers -Werror`, plus `-Wdocumentation` on Clang) × `{Debug, Release}` × `{PROD, ARCX_INTERNAL_TESTS}` instantiating `ARCX_COORD_COMMIT_PERMIT_INIT` and non-`const` `arcx_coord_pause_fn`: **8/8 PASS** (exit `0`).
  - `grep` verification: `23` `_Static_assert`s total (`14` in §1), `0` OS `#if` guards, `0` banned tokens.
  - Prototype counts: `16` Layer 1 (`coord_state.c`), `2` Layer 2a (`coord_shutdown.c`), `6` Layer 2b (`coord_waiter.c`), `16` `ARCX_INTERNAL_TESTS` hooks/getters.
  - Win32 x64 MSVC / `clang-cl`: **`PENDING_USER_WINDOWS_TEST`**; Windows ARM64 `/std:c11 /volatile:iso`: **`NOT_RUN`**.
- **Hard Redlines Verified:** `ARCX_API_FROZEN = 0`, `EXPORT SYMBOLS = 30/30`, zero Coordinator `.c` files.

---

## 1. Verdict

**Verdict: `PASS_WITH_CONDITIONS`** *(internal independent-agent review — NOT human/external final sign-off)*

All **5 High** findings (`V1E-H-01..05`) from Round 1 are **eliminated** in `src/libarcx/coord/coord_internal.h` v1.1 with no residual UB, sole-ownership bind, or C11 atomic data-race trap.

| Category | Count | IDs & Post-Review Integration Status |
|---|---:|---|
| **Critical** | `0` | — |
| **High** | `0` | (`V1E-H-01..05` **ALL FIXED**) |
| **Medium (Round-2)** | `2` | `V11-M-01` (**FIXED post-review in v1.1 freeze**), `V11-M-02` (**FIXED post-review across docs**); `V1E-M-09`/`CH-M-07` remains **DEFERRED** |
| **Low (Round-2)** | `6` | `V11-L-04`, `V11-L-05a/b` (**FIXED post-review**); `V11-L-01`, `V11-L-02`, `V11-L-03`, `V11-L-06` carried into Phase 2–4 implementation checklist |

---

## 2. Prior Round-1 Findings Verification (`V1E-*`)

### High (`5/5` FIXED)
- **`V1E-H-01` — FIXED:** `arcx_coord_reset_commit_uninit()` verifies `(DESTROYED, 0)`, clears `quarantine_reason` to `ARCX_COORD_QREASON_NONE` via `cas_seq` loop inside `coord_state.c`, then runs `CAS((DESTROYED, 0) -> (UNINIT, 0))` fail-closed.
- **`V1E-H-02` — FIXED:** Distinct `ARCX_COORD_LOCK_ERR_CTX_START_MISSING = -11` separates `CTX-C1` caller bug (NO `latch_poison`) from real OS `ARCX_COORD_LOCK_ERR_CLOCK_FAIL = -10`; cancel check (`T-CTX-10`) runs first.
- **`V1E-H-03` — FIXED:** `budget_try_reserve(bytes == 0)` enforces `opt_ctx` cancel -> `CTX-C1` -> deadline -> real clock fault AND transient `begin_commit(0)` / `end_commit()`, rejecting all non-`ACTIVE` states.
- **`V1E-H-04` — FIXED:** `in_flight_release()` guards `(in_flight_slots == NULL && in_flight_cap > 0u)` and `(in_flight_cap == 0u && in_flight_count > 0u)` before iterating, treats `(cap == 0 && count == 0)` as no-op `OK`, clears first match (`break;`), guards `in_flight_count == 0u`, and forbids retrying `unlock != 0`.
- **`V1E-H-05` — FIXED:** `platform.h` untouched; all concurrent `test_cnt` updates & resets use `cas_seq` loops + `memcpy` for `int32_t <-> uint32_t`; `test_cnt` preserved across `R1`.

### Medium (`V1E-M-01..09`) & Low (`V1E-L-01..05`)
- `V1E-M-01`, `V1E-M-02`, `V1E-M-03`, `V1E-M-04`, `V1E-M-05`, `V1E-M-06`, `V1E-M-08`: **FIXED** (with `V11-M-01` & `V11-M-02` closed in the same freeze pass).
- `V1E-M-09` (`CH-M-07`): **DEFERRED** (pre-existing `platform.h:219,225` hooks outside `#if defined(ARCX_INTERNAL_TESTS)`, hidden from `30/30` exports).
- `V1E-L-01`, `V1E-L-02`, `V1E-L-03`: **FIXED**; `V1E-L-04` (`in_flight_acquire/register`): **DEFERRED** to `8.4` BM re-freeze; `V1E-L-05`: Linux **PASS**, Win x64 **`PENDING_USER_WINDOWS_TEST`**, ARM64 **`NOT_RUN`**.

---

## 3. Round-2 New/Residual Findings (`V11-*`)

1. **`V11-M-01` (Medium — FIXED in v1.1 freeze):** `zip_gate_acquire()` previously only captured `local_start_ns` when `start_ns == 0`, risking premature timeout when a timed `opt_ctx` (`start_ns > 0`, e.g. 30 s) entered `zip_gate_acquire` after 6 s. **Fixed:** docblock now mandates capturing `local_start_ns = monotonic_now_ns()` unconditionally whenever `lock_max_wait_ms > 0` for local `cap_ms`, passing caller's `start_ns` separately as `ctx_start_ns` to `lock_or_poison()`.
2. **`V11-M-02` (Medium — FIXED in v1.1 freeze):** Residual v1.0 contradictions in `8.3_COORDINATOR_READINESS.md` (5-arg `lock_or_poison`, `assert(zip_gate_waiters > 0)`, `v1.0`/`b69431e`/Run `#57`), `P1_03_02_COORD_HEADER_REVIEW.md` (`v1.0` heading), and `P1_03_02_COORD_HEADER_ISSUES.md` (`CH-H-03`, `CH-M-05`). **Fixed** across all 3 documents.
3. **`V11-L-01` (Low — Checklist):** Under Option A, `reset_commit_uninit()` clears `quarantine_reason` before `(DESTROYED,0)->(UNINIT,0)` CAS; safe unless Option A is violated (readers still fail closed via `QREASON_NONE -> INTERNAL`).
4. **`V11-L-02` (Low — Checklist):** `budget_try_reserve()` `begin_commit(0)` failure maps to `INTERNAL` (matching `sf_budget_wait_step`); overflow / global-cap exits must also handle `unlock != 0 -> *out_acquired = 0, latch_poison, end_commit, INTERNAL`.
5. **`V11-L-03` (Low — Checklist):** In `lock_or_poison()`/`zip_gate_acquire()`/`sf_budget_wait_step()`/`budget_try_reserve()`, basic arg validation precedes `opt_ctx` cancel check, `arcx_context_get_limits()` failure maps to `INTERNAL` (no poison pre-registration), and mid-loop `begin_commit(0) == ERR_DRAINING` in `zip_gate_acquire()` routes to `cleanup_waiter:` (`exit_rc = INTERNAL`).
6. **`V11-L-04` (Low — FIXED in v1.1 freeze):** Added `(uint32_t)reason` range check note in `reset_commit_quarantine()` against signed-enum negative values.
7. **`V11-L-05` (Low — FIXED in v1.1 freeze):** `in_flight_release()` explicitly requires `in_use == 1u`; `seed_state_for_test()` guards `c->in_flight_slots != NULL` before tail zeroing.
8. **`V11-L-06` (Low — Checklist):** TLS `thread_clock_hook` overrides Coordinator's own monotonic clock reads only — NOT `arcx_context_check_checkpoint()` in `context.c`. Phase 4 (`13-SD-W1`) must account for this when simulating Waiter deadline expiry.

---

## 4. Remaining Gates Before Phase 2–4 Coding
- [x] `coord_internal.h` v1.1 re-reviewed: **`0 Critical / 0 High`** (`PASS_WITH_CONDITIONS`, `V11-M-01`/`V11-M-02` closed)
- [x] Linux GCC `16.2.1` + Clang `23.1.7` strict compile & layout verification: **PASS**
- [x] Windows x64 MSVC & `clang-cl` standalone header check: **12/12 PASS** (@ `5df40cb`; Windows ARM64 = **`NOT_RUN`**)
- [x] `8.2` Context Checkpoint independent technical review: **`ACCEPTED WITH CONDITIONS`** (GPT-6 model review on Run #54 Jobs `158443076707` / `158443075901` / `158443076688`; NOT official OpenAI organizational sign-off; `M-01` `CTX-C1` prod integration remains open)
