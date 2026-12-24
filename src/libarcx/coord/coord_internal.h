#ifndef ARCX_COORD_INTERNAL_H
#define ARCX_COORD_INTERNAL_H

/*
 * ARCX P1-03-02 Coordinator Internal Interface
 * STATUS: FROZEN INTERNAL CONTRACT (v1.1 — Agent D PASS_WITH_CONDITIONS,
 *         0 Critical / 0 High; NO .c IMPL YET).
 *
 * Freezing gate: Implementation agents (Phases 2–4) MUST NOT modify types,
 * bit layouts, error enums, function signatures, or invariants in this header
 * without an explicit re-review and re-freeze cycle.
 *
 * v1.1 changes (resolving P1_03_02_COORD_V1_EXTERNAL_REVIEW.md):
 *   - V1E-H-01: reset_commit_uninit() clears quarantine_reason via cas_seq
 *               inside coord_state.c before (DESTROYED,0)->(UNINIT,0).
 *   - V1E-H-02: Distinct ARCX_COORD_LOCK_ERR_CTX_START_MISSING (-11) separates
 *               CTX-C1 caller bug from real OS ARCX_COORD_LOCK_ERR_CLOCK_FAIL.
 *   - V1E-H-03: budget_try_reserve(bytes == 0) enforces opt_ctx + ACTIVE state.
 *   - V1E-H-04: in_flight_release() guards NULL/cap/count invariants & unlock!=0.
 *   - V1E-H-05: test_cnt updates use cas_seq loops + memcpy (never atomic_init).
 *   - V1E-M-01..M-08 & V1E-L-01..L-04 contracts tightened; V1E-M-09 deferred.
 *
 * Strictly PRIVATE internal header (NEVER include from include/arcx/ or expose
 * in src/libarcx/libarcx.map). Defines the locked Round 7.3 state machine,
 * Option A commit-permit contract, 3-domain lock-free notification sequence
 * counters, Shutdown/Reset diagnostics, private function prototypes, and
 * ARCX_INTERNAL_TESTS deterministic verification hooks.
 *
 * Portability rule: uses ONLY ISO C11 standard types and `arcx_plat_*`
 * primitives from platform/platform.h. Zero OS-specific conditional branches
 * appear in Coordinator structs or signatures; the only conditional fields are
 * Debug (`!NDEBUG`) thread UID validation and `ARCX_INTERNAL_TESTS` counters.
 *
 * Concurrency invariants enforced across coord_state.c, coord_shutdown.c,
 * and coord_waiter.c:
 *   1. ZERO condition variables inside Coordinator (lock-free notify_seq +
 *      bounded unlocked arcx_plat_wait_slice_ms polling only).
 *   2. ZERO blocking mutex lock calls inside Coordinator; acquire mutexes ONLY
 *      while holding an active permit via arcx_coord_mutex_lock_or_poison().
 *   3. ZERO lock nesting between cache_mutex and zip_gate_mutex in any order.
 *   4. ZERO direct atomic member access; use arcx_plat_atomic_u32_* helpers.
 *      coord_state.c is the SOLE writer AND reader of `coord_ctrl` and
 *      `quarantine_reason`; coord_shutdown.c and coord_waiter.c MUST use
 *      coord_state.c helpers for both. `sf_budget_seq`, `zip_gate_seq`, and
 *      `drain_seq` may be read/incremented in coord_waiter.c/coord_shutdown.c
 *      strictly via `arcx_plat_atomic_u32_*` while holding an active permit.
 *   5. Single-scope completion order: unlock -> inc_seq -> end_commit, with
 *      zero Coordinator memory access after a succeeding end_commit CAS.
 *   6. All notify_seq comparisons use `!=` only (never `<` or `>`).
 */

#include <stddef.h>
#include <stdint.h>

#include "arcx/context.h"
#include "arcx/types.h"
#include "platform/platform.h"

/* --------------------------------------------------------------------------
 * 1. State Machine (0..7) & Packed `coord_ctrl` Bit Layout
 * -------------------------------------------------------------------------- */

#define ARCX_COORD_STATE_SHIFT        29u
#define ARCX_COORD_STATE_MASK         UINT32_C(0xE0000000)
#define ARCX_COORD_COMMIT_MASK        UINT32_C(0x1FFFFFFF)
#define ARCX_COORD_ACTIVE_COMMITS_MAX ARCX_COORD_COMMIT_MASK /* 536,870,911 */

/*
 * Wait / lock timing constants (requested slice only; NOT a real-time SLA).
 * Callers MUST measure actual monotonic elapsed time via
 * arcx_plat_monotonic_now_ns() rather than counting sleep slices.
 */
#define ARCX_COORD_LOCK_MAX_WAIT_MS  UINT32_C(5000)
#define ARCX_COORD_WAIT_SLICE_MAX_MS UINT32_C(5)

/*
 * Cooperative probe memory reservation caps (NOT an OS hard RSS sandbox).
 * Shared across ZIP and non-ZIP probes under cache_mutex.
 */
#define ARCX_COORD_PROBE_SINGLE_CAP_BYTES (UINT64_C(16) * UINT64_C(1024) * UINT64_C(1024))
#define ARCX_COORD_PROBE_GLOBAL_CAP_BYTES (UINT64_C(32) * UINT64_C(1024) * UINT64_C(1024))

/*
 * All 3 state bits (31..29) are allocated; no unused sentinel exists.
 * States 4..7 have bit 31 set: all shifts/masks MUST stay on uint32_t.
 */
typedef enum arcx_coord_state {
    ARCX_COORD_UNINIT      = 0u, /* Never initialized, or post-Reset R1 */
    ARCX_COORD_ACTIVE      = 1u, /* Healthy: accepts new work & publish_gate OK */
    ARCX_COORD_DRAINING    = 2u, /* Shutdown active: CLEANUP permits only */
    ARCX_COORD_POISONING   = 3u, /* Poison latched while commits > 0 */
    ARCX_COORD_POISONED    = 4u, /* Terminal (0x80000000): no destroy/reset/free */
    ARCX_COORD_QUARANTINED = 5u, /* Terminal (0xA0000000): no destroy/reset/free */
    ARCX_COORD_DESTROYED   = 6u, /* Internally drained (0xC0000000); join req. */
    ARCX_COORD_FINALIZING  = 7u  /* Exclusive native-destroy window (0xE0000000) */
} arcx_coord_state;

/*
 * Callers MUST validate `st <= 7u` and `cnt <= ARCX_COORD_ACTIVE_COMMITS_MAX`
 * before passing values to ARCX_COORD_PACK(); the masks prevent bit spillover
 * but silently truncate out-of-range arguments.
 */
#define ARCX_COORD_PACK(st, cnt) \
    ((((uint32_t)(st) & UINT32_C(0x7)) << ARCX_COORD_STATE_SHIFT) | \
     ((uint32_t)(cnt) & ARCX_COORD_COMMIT_MASK))
#define ARCX_COORD_GET_STATE(v)   (((uint32_t)(v)) >> ARCX_COORD_STATE_SHIFT)
#define ARCX_COORD_GET_COMMITS(v) (((uint32_t)(v)) & ARCX_COORD_COMMIT_MASK)

/* Compile-time layout & bit-31 safety assertions. */
_Static_assert(ARCX_COORD_STATE_SHIFT == 29u,
               "coord_ctrl state shift must be 29");
_Static_assert((ARCX_COORD_STATE_MASK & ARCX_COORD_COMMIT_MASK) == 0u,
               "coord_ctrl state and commit masks must be disjoint");
_Static_assert((ARCX_COORD_STATE_MASK | ARCX_COORD_COMMIT_MASK) == UINT32_C(0xFFFFFFFF),
               "coord_ctrl masks must partition all 32 bits");
_Static_assert((ARCX_COORD_STATE_MASK >> ARCX_COORD_STATE_SHIFT) == UINT32_C(0x7),
               "coord_ctrl state field must span 3 bits (0..7)");
_Static_assert(ARCX_COORD_ACTIVE_COMMITS_MAX == UINT32_C(0x1FFFFFFF),
               "ARCX_COORD_ACTIVE_COMMITS_MAX must equal 2^29 - 1");
_Static_assert(ARCX_COORD_PACK(ARCX_COORD_POISONED, 0u) == UINT32_C(0x80000000),
               "POISONED encoding must be 0x80000000");
_Static_assert(ARCX_COORD_PACK(ARCX_COORD_QUARANTINED, 0u) == UINT32_C(0xA0000000),
               "QUARANTINED encoding must be 0xA0000000");
_Static_assert(ARCX_COORD_PACK(ARCX_COORD_DESTROYED, 0u) == UINT32_C(0xC0000000),
               "DESTROYED encoding must be 0xC0000000");
_Static_assert(ARCX_COORD_PACK(ARCX_COORD_FINALIZING, 0u) == UINT32_C(0xE0000000),
               "FINALIZING encoding must be 0xE0000000");
_Static_assert(ARCX_COORD_GET_STATE(ARCX_COORD_PACK(ARCX_COORD_ACTIVE, ARCX_COORD_ACTIVE_COMMITS_MAX)) == ARCX_COORD_ACTIVE,
               "ACTIVE state must round-trip at max commits");
_Static_assert(ARCX_COORD_GET_COMMITS(ARCX_COORD_PACK(ARCX_COORD_FINALIZING, ARCX_COORD_ACTIVE_COMMITS_MAX)) == ARCX_COORD_ACTIVE_COMMITS_MAX,
               "max commits must round-trip with bit-31 state");
_Static_assert(ARCX_COORD_PROBE_SINGLE_CAP_BYTES <= ARCX_COORD_PROBE_GLOBAL_CAP_BYTES,
               "single-probe budget cap must not exceed global cap");
_Static_assert(ARCX_COORD_LOCK_MAX_WAIT_MS <= ARCX_PLAT_WAIT_MAX_MS,
               "coordinator lock wait cap must not exceed platform wait cap");
_Static_assert(ARCX_COORD_WAIT_SLICE_MAX_MS <= ARCX_COORD_LOCK_MAX_WAIT_MS,
               "wait slice cap must not exceed lock wait cap");

/* --------------------------------------------------------------------------
 * 2. Coordinator Private Status / Error Enums
 * -------------------------------------------------------------------------- */

/*
 * Private Coordinator control-word CAS outcomes (corresponds to
 * `arcx_coord_ctrl_rc` in P1_03_02_PLATFORM_SYNC_DESIGN.md §4.2).
 */
typedef enum arcx_coord_ctrl_status {
    ARCX_COORD_CTRL_OK                    =   0,
    ARCX_COORD_CTRL_ERR_DRAINING          =  -1, /* DRAINING rejected allow_draining == 0 */
    ARCX_COORD_CTRL_ERR_POISONED          =  -2, /* POISONING or POISONED */
    ARCX_COORD_CTRL_ERR_QUARANTINED       =  -3, /* QUARANTINED */
    ARCX_COORD_CTRL_ERR_NOT_ACTIVE        =  -4, /* UNINIT, DESTROYED, FINALIZING, or precondition mismatch */
    ARCX_COORD_CTRL_ERR_COMMIT_OVERFLOW   =  -5, /* commits == ARCX_COORD_ACTIVE_COMMITS_MAX */
    ARCX_COORD_CTRL_ERR_INVALID_PERMIT    =  -6, /* NULL, inactive, active!=0 on begin, wrong owner/kind/UID */
    ARCX_COORD_CTRL_ERR_UNDERFLOW         =  -7, /* commits == 0 or illegal state in end_commit -> latch_poison */
    ARCX_COORD_CTRL_ERR_ALREADY_STATE     =  -8, /* Idempotent no-op for poison/quarantine in TERMINAL/FINALIZING */
    ARCX_COORD_CTRL_ERR_INVALID_ARG       =  -9, /* c == NULL */
    ARCX_COORD_CTRL_ERR_RESET_INIT_FAILED = -10, /* Reset R2/R4: clean fail/rollback; stayed DESTROYED (retryable) */
    ARCX_COORD_CTRL_ERR_RESET_QUARANTINED = -11  /* Reset R3/R5/R6: live/rollback fail; entered QUARANTINED */
} arcx_coord_ctrl_status;

/*
 * Private Coordinator poison-aware lock acquisition outcomes (corresponds to
 * `arcx_coord_lock_rc` in P1_03_02_PLATFORM_SYNC_DESIGN.md §4.2).
 */
typedef enum arcx_coord_lock_status {
    ARCX_COORD_LOCK_OK               =   0, /* Exclusively acquired; caller owns unlock */
    ARCX_COORD_LOCK_ERR_INVALID_ARG  =  -1, /* NULL, invalid permit, or max_wait_ms > ARCX_PLAT_WAIT_MAX_MS */
    ARCX_COORD_LOCK_ERR_POISONED     =  -2, /* POISONING or POISONED (0 unlock needed) */
    ARCX_COORD_LOCK_ERR_QUARANTINED  =  -3, /* QUARANTINED (0 unlock needed) */
    ARCX_COORD_LOCK_ERR_NOT_ACTIVE   =  -4, /* UNINIT/DESTROYED/FINALIZING or DRAINING with non-CLEANUP permit */
    ARCX_COORD_LOCK_ERR_BUSY_TIMEOUT =  -5, /* Healthy BUSY hit max_wait_ms (0 = single trylock attempt) */
    ARCX_COORD_LOCK_ERR_CANCELLED    =  -6, /* opt_ctx cancelled during backoff */
    ARCX_COORD_LOCK_ERR_DEADLINE     =  -7, /* opt_ctx max_elapsed_ms exceeded during backoff */
    ARCX_COORD_LOCK_ERR_TRYLOCK_FAIL =  -8, /* Precheck or POSIX non-EBUSY trylock error (triggers latch_poison) */
    ARCX_COORD_LOCK_ERR_SLEEP_FAIL        =  -9, /* wait_slice_ms failed (worker: latch_poison; shutdown: try_quarantine) */
    ARCX_COORD_LOCK_ERR_CLOCK_FAIL        = -10, /* Real OS clock fault: monotonic_now_ns()==0 or now<start */
    ARCX_COORD_LOCK_ERR_CTX_START_MISSING = -11  /* CTX-C1 caller bug: max_elapsed_ms>0 && ctx_start_ns==0 (NO poison) */
} arcx_coord_lock_status;

/*
 * Private Coordinator high-level operation result.
 * ARCX_COORD_STATUS_BUSY privately represents design-doc `ARCX_ERR_BUSY`
 * WITHOUT modifying frozen include/arcx/types.h (API approval pending).
 * NEVER cast or pass ARCX_COORD_STATUS_BUSY directly as a public
 * `arcx_error_category`; public API mapping awaits formal API approval.
 */
typedef enum arcx_coord_status {
    ARCX_COORD_STATUS_OK             =  0,
    ARCX_COORD_STATUS_INVALID_ARG    = -1, /* Maps to ARCX_ERR_INVALID_ARGUMENT */
    ARCX_COORD_STATUS_BUSY           = -2, /* Private mapping for design-doc ARCX_ERR_BUSY */
    ARCX_COORD_STATUS_CANCELLED      = -3, /* Maps to ARCX_ERR_CANCELLED */
    ARCX_COORD_STATUS_RESOURCE_LIMIT = -4, /* Maps to ARCX_ERR_RESOURCE_LIMIT */
    ARCX_COORD_STATUS_INTERNAL       = -5  /* Maps to ARCX_ERR_INTERNAL */
} arcx_coord_status;

/* --------------------------------------------------------------------------
 * 3. Option A Thread-Private Stack-Scoped Commit Permit
 * -------------------------------------------------------------------------- */

struct arcx_backend_coordinator;

typedef enum arcx_coord_permit_kind {
    ARCX_COORD_PERMIT_NONE    = 0u,
    ARCX_COORD_PERMIT_ACTIVE  = 1u, /* allow_draining == 0: may write all active domains */
    ARCX_COORD_PERMIT_CLEANUP = 2u  /* allow_draining == 1: own slot/budget/gate cleanup only */
} arcx_coord_permit_kind;

/*
 * Thread-private, stack-scoped permit (Option A).
 *
 * C11 honesty note: C11 has no move-only types or borrow checker. Release
 * builds cannot physically stop assignment-copying or cross-thread pointer
 * sharing (which is C11 UB). Ownership MUST be preserved by:
 *   - Mandatory initialization via ARCX_COORD_COMMIT_PERMIT_INIT
 *   - Single `cleanup:` label per permit scope; never copy or escape `&permit`
 *   - Static audit checks (T-SYNC-12)
 *   - Debug (`!NDEBUG`) `debug_thread_uid == arcx_plat_current_thread_uid()`
 *
 * Validation contract (arcx_coord_permit_validate / end_commit):
 *   1. `c != NULL` (else ARCX_COORD_CTRL_ERR_INVALID_ARG; zero clobber).
 *   2. `permit != NULL && permit->active == 1u && permit->owner == c`
 *      and `permit->kind` in {ACTIVE, CLEANUP} (else ERR_INVALID_PERMIT).
 *   3. In Debug (`!NDEBUG`), `permit->debug_thread_uid != 0u`,
 *      `uid = arcx_plat_current_thread_uid()` must satisfy `uid != 0u`, and
 *      `permit->debug_thread_uid == uid` (else ERR_INVALID_PERMIT).
 *   4. On mismatch (especially `owner != c`), callers MUST NOT clear
 *      `permit->active`. Clearing occurs strictly AFTER validation succeeds
 *      and strictly BEFORE entering the end_commit strong CAS loop.
 */
typedef struct arcx_coord_commit_permit {
    struct arcx_backend_coordinator *owner;
    uint8_t active;      /* 1 only while held after begin_commit OK */
    uint8_t kind;        /* arcx_coord_permit_kind */
    uint8_t reserved[6]; /* Pure zeroed padding; never type-pun */
#if !defined(NDEBUG)
    uint64_t debug_thread_uid; /* Process-unique non-zero UID from platform.h */
#endif
} arcx_coord_commit_permit;

#if !defined(NDEBUG)
#  define ARCX_COORD_COMMIT_PERMIT_INIT { NULL, 0u, 0u, { 0u }, 0u }
#else
#  define ARCX_COORD_COMMIT_PERMIT_INIT { NULL, 0u, 0u, { 0u } }
#endif

_Static_assert(_Alignof(arcx_coord_commit_permit) >= _Alignof(void *),
               "commit_permit must be at least pointer-aligned");
_Static_assert(offsetof(arcx_coord_commit_permit, kind) ==
                   offsetof(arcx_coord_commit_permit, active) + 1u,
               "commit_permit.kind must immediately follow active");
_Static_assert(offsetof(arcx_coord_commit_permit, reserved) ==
                   offsetof(arcx_coord_commit_permit, kind) + 1u,
               "commit_permit.reserved must immediately follow kind");
_Static_assert(sizeof(arcx_coord_commit_permit) >=
                   offsetof(arcx_coord_commit_permit, reserved) + 6u,
               "commit_permit must include 6 reserved padding bytes");
#if !defined(NDEBUG)
_Static_assert(_Alignof(arcx_coord_commit_permit) >= _Alignof(uint64_t),
               "Debug commit_permit must be 8-byte aligned for debug_thread_uid");
_Static_assert((offsetof(arcx_coord_commit_permit, debug_thread_uid) % _Alignof(uint64_t)) == 0u,
               "commit_permit.debug_thread_uid must be naturally 8-byte aligned");
_Static_assert(offsetof(arcx_coord_commit_permit, debug_thread_uid) >=
                   offsetof(arcx_coord_commit_permit, reserved) + 6u,
               "debug_thread_uid must not overlap reserved bytes");
#endif

/* --------------------------------------------------------------------------
 * 4. Lifecycle, Quarantine & Diagnostic Types
 * -------------------------------------------------------------------------- */

typedef enum arcx_mutex_life {
    ARCX_MUTEX_LIFE_LIVE           = 0u,
    ARCX_MUTEX_LIFE_DESTROYED      = 1u,
    ARCX_MUTEX_LIFE_DESTROY_FAILED = 2u
} arcx_mutex_life;

/*
 * Write-once quarantine reason stored in `quarantine_reason` via
 * CAS(NONE -> reason). Valid ONLY after observing
 * ARCX_COORD_GET_STATE(load_seq(&c->coord_ctrl)) == ARCX_COORD_QUARANTINED.
 */
typedef enum arcx_coord_quarantine_reason {
    ARCX_COORD_QREASON_NONE                   = 0u,
    ARCX_COORD_QREASON_SHUTDOWN_TIMEOUT       = 1u,
    ARCX_COORD_QREASON_CLOCK_ERROR            = 2u,
    ARCX_COORD_QREASON_SHUTDOWN_SLEEP_ERROR   = 3u,
    ARCX_COORD_QREASON_PARTIAL_DESTROY_FAILED = 4u,
    ARCX_COORD_QREASON_RESET_REINIT_FAILED    = 5u
} arcx_coord_quarantine_reason;

typedef enum arcx_coord_mutex_role {
    ARCX_COORD_MUTEX_NONE  = 0u,
    ARCX_COORD_MUTEX_CACHE = 1u,
    ARCX_COORD_MUTEX_ZIP   = 2u
} arcx_coord_mutex_role;

typedef struct arcx_coord_destroy_diag {
    int32_t rc;                  /* Wrapper return: 0 (OK) or -1 (failed) */
    arcx_os_error_domain domain; /* Saved OS error domain */
    int64_t os_code;             /* Saved positive errno / GetLastError() */
} arcx_coord_destroy_diag;

typedef struct arcx_coord_reset_err_slot {
    arcx_coord_mutex_role mutex_role;
    int32_t rc;                  /* Wrapper rc: 0 / -1 / -2 */
    arcx_os_error_domain domain; /* Saved OS error domain */
    int64_t os_code;             /* Saved errno / Win32 DWORD */
    uint8_t attr_cleanup_unconfirmed; /* 1 if POSIX attr_destroy failed during init */
    uint8_t reserved[7];
} arcx_coord_reset_err_slot;

/*
 * Persistent Reset diagnostics (separate from Shutdown rc_*_destroy).
 * Three isolated slots ensure init failure, attr_destroy secondary failure,
 * and rollback destroy failure never overwrite one another.
 */
typedef struct arcx_coord_reset_diag {
    arcx_coord_reset_err_slot primary_init_error;
    arcx_coord_reset_err_slot secondary_init_error;
    arcx_coord_reset_err_slot rollback_destroy_error;
} arcx_coord_reset_diag;

/* --------------------------------------------------------------------------
 * 5. Single-Flight Slot Descriptor (COND-02: `(cache_key_hash, start_epoch)`)
 * -------------------------------------------------------------------------- */

typedef struct arcx_coord_in_flight_slot {
    uint64_t cache_key_hash; /* Paired with full key digest in 8.4 BM layer */
    uint64_t start_epoch;    /* Stale probes remove only their own epoch */
    uint8_t in_use;          /* 0 = free, 1 = occupied */
    uint8_t reserved[7];
} arcx_coord_in_flight_slot;

_Static_assert(sizeof(arcx_coord_in_flight_slot) == 24u,
               "arcx_coord_in_flight_slot layout must be 24 bytes");

/* --------------------------------------------------------------------------
 * 6. Internal Test Hook Types & Counter Storage (ARCX_INTERNAL_TESTS ONLY)
 * -------------------------------------------------------------------------- */

#if defined(ARCX_INTERNAL_TESTS)

/* All 16 deterministic pause points (P1_03_02_PREREQUISITE_TEST_PLAN.md:7). */
typedef enum arcx_coord_pause_point {
    ARCX_COORD_PAUSE_BEFORE_BEGIN_FINALIZE           = 0u,
    ARCX_COORD_PAUSE_BEFORE_LATCH_POISON             = 1u,
    ARCX_COORD_PAUSE_BEFORE_TRY_QUARANTINE           = 2u,
    ARCX_COORD_PAUSE_AFTER_LOCK_BEFORE_WRITE         = 3u,
    ARCX_COORD_PAUSE_AFTER_SHARED_WRITE_BEFORE_UNLOCK = 4u,
    ARCX_COORD_PAUSE_AFTER_UNLOCK_BEFORE_INC_SEQ     = 5u,
    ARCX_COORD_PAUSE_AFTER_INC_SEQ_BEFORE_END_COMMIT = 6u,
    ARCX_COORD_PAUSE_BEFORE_END_COMMIT               = 7u,
    ARCX_COORD_PAUSE_AFTER_STEP2_BEFORE_STEP3        = 8u,
    ARCX_COORD_PAUSE_BEFORE_TRYLOCK                  = 9u,
    ARCX_COORD_PAUSE_AFTER_PUBLISH_GATE              = 10u,
    ARCX_COORD_PAUSE_BEFORE_FINISH_FINALIZE          = 11u,
    ARCX_COORD_PAUSE_WAITER_SLEEPING_NO_PERMIT       = 12u,
    ARCX_COORD_PAUSE_BEFORE_WAITER_REACQUIRE_COMMIT  = 13u,
    ARCX_COORD_PAUSE_REGISTERED_BEFORE_FIRST_SLEEP   = 14u,
    ARCX_COORD_PAUSE_BEFORE_WAITER_CLEANUP_COMMIT    = 15u,
    ARCX_COORD_PAUSE_POINT_COUNT                     = 16u
} arcx_coord_pause_point;

_Static_assert(ARCX_COORD_PAUSE_POINT_COUNT == 16u,
               "coord test plan defines exactly 16 pause points");

typedef enum arcx_coord_destroy_order {
    ARCX_COORD_DESTROY_ORDER_CACHE_FIRST = 0u, /* Production fixed order */
    ARCX_COORD_DESTROY_ORDER_ZIP_FIRST   = 1u  /* Test-only 13-SD-N Order 2 symmetry */
} arcx_coord_destroy_order;

typedef enum arcx_coord_fault_phase {
    ARCX_COORD_FAULT_PHASE_SHUTDOWN_DESTROY       = 0u,
    ARCX_COORD_FAULT_PHASE_RESET_INIT             = 1u,
    ARCX_COORD_FAULT_PHASE_RESET_ROLLBACK_DESTROY = 2u
} arcx_coord_fault_phase;

/*
 * Plain snapshot of observable test counters (returned by getter).
 * Includes all counters listed in P1_03_02_PREREQUISITE_TEST_PLAN.md:9
 * plus waiter post-wake delta counters for 13-SD-Q5 / 13-SD-W3.
 */
typedef struct arcx_coord_test_counters {
    uint32_t cache_init_count;
    uint32_t zip_init_count;
    uint32_t cache_destroy_count;
    uint32_t zip_destroy_count;
    uint32_t rollback_destroy_count;
    uint32_t attr_init_count;
    uint32_t attr_destroy_count;
    uint32_t cache_lock_attempts;
    uint32_t zip_lock_attempts;
    uint32_t cache_unlock_count;
    uint32_t zip_unlock_count;
    uint32_t shared_write_count;
    uint32_t sf_budget_seq_inc_count;
    uint32_t zip_gate_seq_inc_count;
    uint32_t drain_seq_inc_count;
    uint32_t try_quarantine_count;
    int32_t last_try_quarantine_rc;
    int32_t last_latch_poison_rc;
    uint32_t post_destroy_op_count; /* Excludes legal Reset re-init calls */
    uint32_t reset_count;
    uint32_t free_count;
    /* Waiter post-wake delta counters */
    uint32_t waiter_begin_commit_ok;
    uint32_t waiter_end_commit_calls;
    uint32_t waiter_lock_attempts;
    uint32_t waiter_shared_writes;
} arcx_coord_test_counters;

/*
 * Race-free atomic backing storage embedded inside arcx_backend_coordinator.
 * V1E-H-05 contract:
 *   - NEVER call arcx_plat_atomic_u32_init() (`atomic_init`) on a published
 *     instance. All concurrent writes (incl. `last_*_rc_bits` and counter
 *     reset functions) MUST use `cas_seq` loops.
 *   - Negative `int32_t` <-> `uint32_t` bit conversion for `last_*_rc_bits`
 *     MUST use `memcpy(&u, &i, sizeof(u))` (never implementation-defined casts).
 *   - `reset_test_counters_for_test` / `reset_waiter_deltas_for_test` use
 *     `cas_seq` zeroing loops; tests should call them at single-threaded
 *     window boundaries for deterministic delta snapshots.
 *   - `test_cnt` is preserved across Reset R1 so tests can observe Reset/init
 *     and rollback counters.
 */
typedef struct arcx_coord_test_counters_atomic {
    arcx_plat_atomic_u32 cache_init_count;
    arcx_plat_atomic_u32 zip_init_count;
    arcx_plat_atomic_u32 cache_destroy_count;
    arcx_plat_atomic_u32 zip_destroy_count;
    arcx_plat_atomic_u32 rollback_destroy_count;
    arcx_plat_atomic_u32 attr_init_count;
    arcx_plat_atomic_u32 attr_destroy_count;
    arcx_plat_atomic_u32 cache_lock_attempts;
    arcx_plat_atomic_u32 zip_lock_attempts;
    arcx_plat_atomic_u32 cache_unlock_count;
    arcx_plat_atomic_u32 zip_unlock_count;
    arcx_plat_atomic_u32 shared_write_count;
    arcx_plat_atomic_u32 sf_budget_seq_inc_count;
    arcx_plat_atomic_u32 zip_gate_seq_inc_count;
    arcx_plat_atomic_u32 drain_seq_inc_count;
    arcx_plat_atomic_u32 try_quarantine_count;
    arcx_plat_atomic_u32 last_try_quarantine_rc_bits;
    arcx_plat_atomic_u32 last_latch_poison_rc_bits;
    arcx_plat_atomic_u32 post_destroy_op_count;
    arcx_plat_atomic_u32 reset_count;
    arcx_plat_atomic_u32 free_count;
    arcx_plat_atomic_u32 waiter_begin_commit_ok;
    arcx_plat_atomic_u32 waiter_end_commit_calls;
    arcx_plat_atomic_u32 waiter_lock_attempts;
    arcx_plat_atomic_u32 waiter_shared_writes;
} arcx_coord_test_counters_atomic;

/* Deterministic test-seeding descriptor (for single-threaded setup only). */
typedef struct arcx_coord_seed_state {
    uint8_t set_ctrl;
    uint8_t set_seqs;
    uint8_t set_cache_domain;
    uint8_t set_zip_domain;
    uint8_t set_mutex_flags;
    uint8_t set_quarantine_reason;
    uint8_t set_destroy_diags;
    uint8_t set_reset_diag;

    arcx_coord_state state;
    uint32_t active_commits; /* Up to ARCX_COORD_ACTIVE_COMMITS_MAX */

    uint32_t sf_budget_seq;  /* e.g. UINT32_MAX - 1u for wraparound tests */
    uint32_t zip_gate_seq;
    uint32_t drain_seq;

    uint64_t probe_epoch;
    uint64_t active_probe_budget_bytes;
    uint32_t in_flight_count;
    uint32_t seed_slot_count; /* Optional: copied into c->in_flight_slots[0..N-1] */
    const arcx_coord_in_flight_slot *seed_slots; /* Nullable; ignored if count == 0 */

    uint32_t zip_gate_busy;
    uint32_t zip_gate_waiters;

    uint8_t cache_initialized;
    uint8_t zip_initialized;
    arcx_mutex_life cache_life;
    arcx_mutex_life zip_gate_life;

    arcx_coord_quarantine_reason quarantine_reason;
    arcx_coord_destroy_diag rc_cache_destroy;
    arcx_coord_destroy_diag rc_zip_destroy;
    arcx_coord_reset_diag reset_diag;
} arcx_coord_seed_state;

#endif /* ARCX_INTERNAL_TESTS */

/* --------------------------------------------------------------------------
 * 7. Private Coordinator Structure (Shared POSIX / Win32 Layout)
 * -------------------------------------------------------------------------- */

typedef struct arcx_backend_coordinator {
    /* Control word & 3 isolated lock-free notify domains (use atomic helpers only). */
    arcx_plat_atomic_u32 coord_ctrl;        /* [state:3 | active_commits:29] */
    arcx_plat_atomic_u32 sf_budget_seq;     /* Domain 1: epoch / in_flight / budget */
    arcx_plat_atomic_u32 zip_gate_seq;      /* Domain 2: zip_gate_busy / handoff */
    arcx_plat_atomic_u32 drain_seq;         /* Domain 3: Shutdown quiescence wake */
    arcx_plat_atomic_u32 quarantine_reason; /* Write-once CAS(NONE -> reason) */

    /* Mutex Domain A: cache_mutex (NEVER nest with zip_gate_mutex). */
    arcx_plat_mutex cache_mutex;
    arcx_mutex_life cache_life;
    uint64_t probe_epoch;
    uint64_t active_probe_budget_bytes; /* Cooperative <= 32 MiB */
    uint32_t in_flight_count;           /* Tracked with in_flight_slots */
    uint32_t in_flight_cap;
    arcx_coord_in_flight_slot *in_flight_slots;

    /* Mutex Domain B: zip_gate_mutex (NEVER nest with cache_mutex). */
    arcx_plat_mutex zip_gate_mutex;
    arcx_mutex_life zip_gate_life;
    uint32_t zip_gate_busy;             /* 0 = free, 1 = busy */
    uint32_t zip_gate_waiters;          /* Guarded against UINT32_MAX */

    /* Diagnostics (Shutdown written before finish_finalize CAS; Reset under Option A). */
    arcx_coord_destroy_diag rc_cache_destroy;
    arcx_coord_destroy_diag rc_zip_destroy;
    arcx_coord_reset_diag reset_diag;

#if defined(ARCX_INTERNAL_TESTS)
    arcx_coord_test_counters_atomic test_cnt;
#endif
} arcx_backend_coordinator;

/* --------------------------------------------------------------------------
 * 8. Layer 1 Prototypes — coord_state.c
 *    (SOLE owner of `coord_ctrl` & `quarantine_reason` reads/writes, permit
 *    validation, and poison-aware lock acquisition.)
 * -------------------------------------------------------------------------- */

/*
 * Wait-free seq_cst snapshot of `coord_ctrl` into decoded state & commits.
 * Returns ARCX_COORD_CTRL_OK, or ARCX_COORD_CTRL_ERR_INVALID_ARG if
 * c == NULL (leaving non-NULL outputs unchanged). Either output pointer may
 * be NULL. Used by coord_shutdown.c (e.g. after begin_drain/try_quarantine
 * non-OK) and coord_waiter.c without touching raw `coord_ctrl`.
 */
arcx_coord_ctrl_status arcx_coord_get_ctrl_snapshot(
    struct arcx_backend_coordinator *c,
    arcx_coord_state *out_state,
    uint32_t *out_commits
);

/*
 * Write-once seq_cst CAS(NONE -> reason) on `quarantine_reason`.
 * Caller MUST NOT pass ARCX_COORD_QREASON_NONE. Returns ARCX_COORD_CTRL_OK
 * if CAS succeeded, ARCX_COORD_CTRL_ERR_ALREADY_STATE if already non-NONE,
 * or ARCX_COORD_CTRL_ERR_INVALID_ARG if c == NULL or reason invalid/NONE.
 * Stored reason is valid ONLY after observing state == ARCX_COORD_QUARANTINED.
 */
arcx_coord_ctrl_status arcx_coord_latch_quarantine_reason(
    struct arcx_backend_coordinator *c,
    arcx_coord_quarantine_reason reason
);

/*
 * Wait-free seq_cst read of `quarantine_reason`.
 * Returns ARCX_COORD_QREASON_NONE if c == NULL or unset. Caller MUST first
 * observe state == ARCX_COORD_QUARANTINED before acting on the reason.
 */
arcx_coord_quarantine_reason arcx_coord_get_quarantine_reason(
    struct arcx_backend_coordinator *c
);

/*
 * Validates permit ownership contract (see §3).
 * Returns ARCX_COORD_CTRL_OK, ARCX_COORD_CTRL_ERR_INVALID_ARG (c == NULL),
 * or ARCX_COORD_CTRL_ERR_INVALID_PERMIT (never clears permit->active).
 */
arcx_coord_ctrl_status arcx_coord_permit_validate(
    const struct arcx_backend_coordinator *c,
    const arcx_coord_commit_permit *permit
);

/*
 * CAS (UNINIT, 0) -> (ACTIVE, 0).
 * Requires both cache_mutex and zip_gate_mutex to have {initialized == 1, life == LIVE}.
 */
arcx_coord_ctrl_status arcx_coord_init_activate(
    struct arcx_backend_coordinator *c
);

/*
 * Acquires a stack-scoped commit permit.
 * Check order:
 *   1. c == NULL -> ARCX_COORD_CTRL_ERR_INVALID_ARG (zero clobber).
 *   2. out_permit == NULL -> ARCX_COORD_CTRL_ERR_INVALID_PERMIT.
 *   3. out_permit->active != 0 -> ARCX_COORD_CTRL_ERR_INVALID_PERMIT (no clobber).
 *   4. State check (UNINIT/DESTROYED/FINALIZING -> ERR_NOT_ACTIVE;
 *      POISONING/POISONED -> ERR_POISONED; QUARANTINED -> ERR_QUARANTINED;
 *      DRAINING && !allow_draining -> ERR_DRAINING).
 *   5. cnt == ARCX_COORD_ACTIVE_COMMITS_MAX -> ARCX_COORD_CTRL_ERR_COMMIT_OVERFLOW.
 *   6. Debug (!NDEBUG): if arcx_plat_current_thread_uid() == 0u, fail closed
 *      with ARCX_COORD_CTRL_ERR_INVALID_PERMIT (zero *out_permit, no CAS).
 * `allow_draining` is normalized as boolean (0 -> ACTIVE, non-zero -> CLEANUP).
 * Clean rejection zeroes all fields of *out_permit (including Debug UID).
 */
arcx_coord_ctrl_status arcx_coord_begin_commit(
    struct arcx_backend_coordinator *c,
    int allow_draining,
    arcx_coord_commit_permit *out_permit
);

/*
 * Releases a stack-scoped commit permit.
 * Check order: c == NULL (INVALID_ARG, no clobber, *out_post_state unchanged),
 * permit validation (INVALID_PERMIT, owner != c MUST NOT clear permit->active,
 * *out_post_state unchanged). Clears all permit fields strictly AFTER
 * validation succeeds and strictly BEFORE entering the strong CAS loop.
 * On `cnt == 0` or illegal state (UNINIT/POISONED/DESTROYED/FINALIZING),
 * leaves *out_post_state unchanged, calls arcx_coord_latch_poison(c), and
 * returns ARCX_COORD_CTRL_ERR_UNDERFLOW.
 * On ARCX_COORD_CTRL_OK, the succeeding `cas_seq` IS strictly the last memory
 * access to `c`; optional *out_post_state receives local `next_st` only.
 */
arcx_coord_ctrl_status arcx_coord_end_commit(
    struct arcx_backend_coordinator *c,
    arcx_coord_commit_permit *permit,
    arcx_coord_state *out_post_state
);

/*
 * CAS (ACTIVE|DRAINING, cnt) -> (cnt > 0 ? POISONING : POISONED, cnt).
 * Returns ERR_ALREADY_STATE in POISONING/POISONED/QUARANTINED/FINALIZING;
 * ERR_NOT_ACTIVE in UNINIT/DESTROYED; INVALID_ARG if c == NULL.
 */
arcx_coord_ctrl_status arcx_coord_latch_poison(
    struct arcx_backend_coordinator *c
);

/*
 * Wait-free report publish linearization check (Scheme B).
 * Uses ARCX_COORD_GET_STATE(load_seq(&c->coord_ctrl)) == ARCX_COORD_ACTIVE:
 *   c == NULL               -> INVALID_ARG
 *   ACTIVE                  -> OK
 *   DRAINING                -> ERR_DRAINING
 *   POISONING / POISONED    -> ERR_POISONED
 *   QUARANTINED             -> ERR_QUARANTINED
 *   UNINIT/DESTROYED/FINAL. -> ERR_NOT_ACTIVE
 */
arcx_coord_ctrl_status arcx_coord_publish_gate(
    struct arcx_backend_coordinator *c
);

/* CAS (ACTIVE, cnt) -> (DRAINING, cnt). */
arcx_coord_ctrl_status arcx_coord_begin_drain(
    struct arcx_backend_coordinator *c
);

/*
 * CAS (DRAINING, cnt) -> (QUARANTINED, cnt) — NEVER a blind store.
 * Returns ERR_ALREADY_STATE in POISONING/POISONED/QUARANTINED/FINALIZING;
 * callers receiving ERR_ALREADY_STATE MUST re-read coord_ctrl via
 * arcx_coord_get_ctrl_snapshot().
 */
arcx_coord_ctrl_status arcx_coord_try_quarantine(
    struct arcx_backend_coordinator *c
);

/* CAS (DRAINING, 0) -> (FINALIZING, 0); sole winner owns native destroy(). */
arcx_coord_ctrl_status arcx_coord_begin_finalize(
    struct arcx_backend_coordinator *c
);

/*
 * CAS (FINALIZING, 0) -> (all_native_destroyed_ok ? DESTROYED : QUARANTINED, 0).
 *   - c == NULL -> ARCX_COORD_CTRL_ERR_INVALID_ARG.
 *   - Destroy diagnostics (`rc_cache_destroy` / `rc_zip_destroy`) and per-lock
 *     `life`/`initialized` MUST be written BEFORE this CAS.
 *   - Precondition when `all_native_destroyed_ok == 0`: `quarantine_reason`
 *     MUST already be non-NONE (else fail closed with ERR_NOT_ACTIVE; never
 *     transition to QUARANTINED without a reason).
 *   - On unexpected CAS failure: fail closed (never return OK, never
 *     blind-store, never retry destroy(), never free(c)).
 */
arcx_coord_ctrl_status arcx_coord_finish_finalize(
    struct arcx_backend_coordinator *c,
    int all_native_destroyed_ok
);

/*
 * Option A Reset-only coord_ctrl helpers (keeps coord_state.c sole writer).
 * Caller MUST guarantee Option A external join & Reset Steps 1..4 passed.
 *
 * arcx_coord_reset_commit_uninit (R1):
 *   Check order:
 *     1. c == NULL -> ARCX_COORD_CTRL_ERR_INVALID_ARG.
 *     2. Verify load_seq(&c->coord_ctrl) == (DESTROYED, 0) (else per-state
 *        error with ZERO writes).
 *     3. Clear `quarantine_reason` to ARCX_COORD_QREASON_NONE via a `cas_seq`
 *        loop (NEVER `atomic_init`) strictly BEFORE the state CAS.
 *     4. Execute CAS (DESTROYED, 0) -> (UNINIT, 0). On unexpected CAS failure:
 *        return per-state error (fail closed; NEVER blind-store UNINIT).
 *
 * arcx_coord_reset_commit_quarantine (R3/R5/R6):
 *   Check order:
 *     1. c == NULL -> ARCX_COORD_CTRL_ERR_INVALID_ARG.
 *     2. `(uint32_t)reason == ARCX_COORD_QREASON_NONE ||
 *         (uint32_t)reason > ARCX_COORD_QREASON_RESET_REINIT_FAILED` -> INVALID_ARG
 *        (cast to uint32_t guards against negative forged enum values, V11-L-04).
 *     3. Verify load_seq(&c->coord_ctrl) == (DESTROYED, 0) FIRST (else return
 *        per-state error with ZERO writes to quarantine_reason or coord_ctrl).
 *     4. Execute CAS(NONE -> reason) on `quarantine_reason` (if already
 *        non-NONE, preserve the first latched reason — write-once semantics).
 *     5. Execute CAS (DESTROYED, 0) -> (QUARANTINED, 0). Never calls
 *        try_quarantine(). On unexpected CAS failure: fail closed (never
 *        blind-store QUARANTINED).
 */
arcx_coord_ctrl_status arcx_coord_reset_commit_uninit(
    struct arcx_backend_coordinator *c
);
arcx_coord_ctrl_status arcx_coord_reset_commit_quarantine(
    struct arcx_backend_coordinator *c,
    arcx_coord_quarantine_reason reason
);

/*
 * Poison-aware non-blocking mutex acquisition (requires an active held_permit).
 * Domain check: `m` MUST equal `&c->cache_mutex` or `&c->zip_gate_mutex`
 * (else ARCX_COORD_LOCK_ERR_INVALID_ARG).
 * Timing & precedence separation (T-CTX-10, V1E-H-02):
 *   1. If `opt_ctx != NULL && arcx_context_is_cancelled(opt_ctx)` -> return
 *      ARCX_COORD_LOCK_ERR_CANCELLED (strictly beats CTX-C1, deadline, and
 *      real clock fault).
 *   2. `ctx_start_ns`: caller-captured start timestamp for `opt_ctx` deadline
 *      checking (CTX-C1: if `opt_ctx != NULL && max_elapsed_ms > 0 &&
 *      ctx_start_ns == 0`, return ARCX_COORD_LOCK_ERR_CTX_START_MISSING (-11)
 *      — caller bug, NO latch_poison(c)). Ignored when `opt_ctx == NULL` or
 *      `max_elapsed_ms == 0`.
 *   3. `max_wait_ms`: bounded local wait budget for acquiring `m`
 *      (`<= ARCX_PLAT_WAIT_MAX_MS`; `0` = single trylock attempt only and
 *      skips monotonic_now_ns() completely).
 *   4. ARCX_COORD_LOCK_ERR_CLOCK_FAIL (-10) is reserved EXCLUSIVELY for real
 *      OS clock faults (monotonic_now_ns() == 0 or now < start).
 * Checks coord_ctrl + optional opt_ctx on all initial yield iterations and every
 * sleep slice, and re-checks coord_ctrl immediately after trylock == ACQUIRED:
 *   - If ineligible for held_permit, unlock `m` immediately with 0 writes.
 *   - If that immediate post-trylock `arcx_plat_mutex_unlock(m) != 0` fails,
 *     DO NOT retry unlock, call arcx_coord_latch_poison(c), and return
 *     ARCX_COORD_LOCK_ERR_TRYLOCK_FAIL (never mask as ERR_NOT_ACTIVE!).
 * Failure policy:
 *   - Calls arcx_coord_latch_poison(c) internally on TRYLOCK_FAIL (incl.
 *     post-trylock unlock failure above).
 *   - Returns SLEEP_FAIL / CLOCK_FAIL WITHOUT calling latch_poison(c) so
 *     callers distinguish worker policy (latch_poison) from Shutdown Step 1/2
 *     CLEANUP policy (latch_quarantine_reason + try_quarantine).
 *   - Returns CTX_START_MISSING WITHOUT calling latch_poison(c).
 *   - ARCX_COORD_LOCK_ERR_NOT_ACTIVE collapses DRAINING (non-CLEANUP permit)
 *     with UNINIT/DESTROYED/FINALIZING. ACTIVE-permit callers encountering
 *     DRAINING mid-backoff MUST drop the ACTIVE permit and acquire a CLEANUP
 *     permit to clean Rows 4–7.
 */
arcx_coord_lock_status arcx_coord_mutex_lock_or_poison(
    struct arcx_backend_coordinator *c,
    arcx_plat_mutex *m,
    const arcx_coord_commit_permit *held_permit,
    const arcx_context *opt_ctx,
    uint64_t ctx_start_ns,
    uint32_t max_wait_ms
);

/* --------------------------------------------------------------------------
 * 9. Layer 2a Prototypes — coord_shutdown.c
 *    (5-field quiescence Steps 0-4 & Option A Reset R1-R7.)
 * -------------------------------------------------------------------------- */

/*
 * Executes Shutdown Steps 0..4 (fixed destroy order: cache_mutex then
 * zip_gate_mutex, stop on first error, partial destroy -> QUARANTINED).
 *   - c == NULL or UNINIT -> ARCX_COORD_STATUS_INVALID_ARG.
 *   - DESTROYED (repeat call) -> ARCX_COORD_STATUS_OK (0 destroys).
 *   - Concurrent DRAINING / FINALIZING -> ARCX_COORD_STATUS_BUSY (0 destroys).
 *   - QUARANTINED (sticky repeat call, 0 destroys): read quarantine_reason via
 *     arcx_coord_get_quarantine_reason(): SHUTDOWN_TIMEOUT -> BUSY;
 *     PARTIAL_DESTROY_FAILED with POSIX EBUSY -> BUSY (terminal, non-retryable);
 *     CLOCK_ERROR / SHUTDOWN_SLEEP_ERROR / RESET_REINIT_FAILED / Win32 or
 *     non-EBUSY destroy fail / QREASON_NONE fallback -> INTERNAL.
 *   - POISONING / POISONED -> ARCX_COORD_STATUS_INTERNAL (0 try_quarantine,
 *     0 destroys).
 *   - `remaining_ms`: if `elapsed_ms >= ARCX_COORD_LOCK_MAX_WAIT_MS` before
 *     Step 1 or Step 2, MUST NOT underflow or pass 0 to lock_or_poison;
 *     immediately latch SHUTDOWN_TIMEOUT + try_quarantine() (re-read via
 *     arcx_coord_get_ctrl_snapshot() on ERR_ALREADY_STATE).
 *   - On SHUTDOWN_SLEEP_ERROR or CLOCK_ERROR (outer loop or lock_or_poison),
 *     latch reason + try_quarantine() (do NOT call latch_poison()).
 *   - Step 4 (FINALIZING owner): destroy cache_mutex, then zip_gate_mutex;
 *     stop on first failure. On failure: capture {rc, domain, os_code} via
 *     arcx_plat_capture_os_error() into rc_cache_destroy / rc_zip_destroy,
 *     set per-lock life (DESTROYED with initialized=0, DESTROY_FAILED keeping
 *     pre-call initialized unchanged, untouched lock stays LIVE), call
 *     arcx_coord_latch_quarantine_reason(c, PARTIAL_DESTROY_FAILED), then
 *     call arcx_coord_finish_finalize(c, 0).
 *   - On finish_finalize(0/1) unexpected CAS failure: fail closed (INTERNAL,
 *     never return OK, never blind-store, never retry destroy(), never free(c)).
 */
arcx_coord_status arcx_coord_shutdown(struct arcx_backend_coordinator *c);

/*
 * Option A external-join-only transactional Reset (R1-R7).
 * Caller MUST guarantee all external threads have exited/joined.
 * Steps 1-4 MUST ALL pass before clearing reset_diag or mutating any field:
 *   1. c == NULL -> ARCX_COORD_CTRL_ERR_INVALID_ARG.
 *   2. Exact coord_ctrl == (DESTROYED, 0) via get_ctrl_snapshot():
 *      POISONING/POISONED -> ERR_POISONED; QUARANTINED -> ERR_QUARANTINED;
 *      UNINIT/ACTIVE/DRAINING/FINALIZING/(DESTROYED, cnt!=0) -> ERR_NOT_ACTIVE.
 *   3. cache_mutex.initialized == 0 && zip_gate_mutex.initialized == 0
 *      (else ERR_NOT_ACTIVE).
 *   4. !(in_flight_slots == NULL && in_flight_cap != 0) &&
 *      ((size_t)in_flight_cap <= SIZE_MAX / sizeof(*in_flight_slots))
 *      (else ERR_NOT_ACTIVE).
 *
 *   - R1 (both re-init OK): zero sf_budget_seq, zip_gate_seq, drain_seq (via
 *     cas_seq loops), probe_epoch, active_probe_budget_bytes, in_flight_count,
 *     in_flight_slots[0..in_flight_cap-1] ONLY WHEN `in_flight_cap > 0u`
 *     (NEVER call memset(NULL, 0, 0)!), zip_gate_busy, zip_gate_waiters,
 *     rc_cache_destroy, rc_zip_destroy, reset_diag; set both life = LIVE;
 *     preserve `test_cnt` (ARCX_INTERNAL_TESTS); call
 *     arcx_coord_reset_commit_uninit(c) (which clears quarantine_reason via
 *     cas_seq before (DESTROYED,0)->(UNINIT,0)). If reset_commit_uninit()
 *     unexpectedly fails: fail closed, return its error (never return OK or
 *     blind-store UNINIT).
 *   - R2 (cache=-1 clean): no zip init, no extra destroy, snapshot TLS
 *     arcx_plat_sync_get_last_diag() -> both {0, DESTROYED}, keep
 *     rc_*_destroy, stay (DESTROYED,0), return ERR_RESET_INIT_FAILED (-10).
 *   - R3 (cache=-2 live rollback fail): no zip init/retry/re-init/free;
 *     snapshot TLS diag -> cache {1, DESTROY_FAILED}, zip {0, DESTROYED};
 *     call reset_commit_quarantine(c, RESET_REINIT_FAILED), return -11.
 *   - R4 (cache=0, zip=-1 clean, rollback cache=0): snapshot zip TLS diag
 *     BEFORE rollback destroy -> both {0, DESTROYED}, keep rc_*_destroy,
 *     stay (DESTROYED,0), return ERR_RESET_INIT_FAILED (-10).
 *   - R5 (cache=0, zip=-1 clean, rollback cache=-1): snapshot zip TLS diag
 *     BEFORE rollback; capture rollback error directly via
 *     arcx_plat_capture_os_error() into rollback_destroy_error (never stale
 *     TLS init diag) without overwriting primary/secondary -> cache
 *     {1, DESTROY_FAILED}, zip {0, DESTROYED}; call
 *     reset_commit_quarantine(c, RESET_REINIT_FAILED), return -11.
 *   - R6 (cache=0, zip=-2 live rollback fail, Policy 1): snapshot zip TLS
 *     diag -> zip {1, DESTROY_FAILED}; single rollback destroy on cache_mutex
 *     (0 -> {0, DESTROYED}; -1 -> {1, DESTROY_FAILED} + capture rollback err
 *     independently); call reset_commit_quarantine(c, RESET_REINIT_FAILED),
 *     return -11.
 */
arcx_coord_ctrl_status arcx_coord_reset_after_external_join(
    struct arcx_backend_coordinator *c
);

/* --------------------------------------------------------------------------
 * 10. Layer 2b Prototypes — coord_waiter.c
 *     (F-02 Scheme A ZIP gate waiter & Single-Flight / BudgetPool helpers.)
 * -------------------------------------------------------------------------- */

/*
 * Acquires the ZIP gate (`zip_gate_busy: 0 -> 1`) using F-02 Scheme A with a
 * thread-private `registered` flag and `cleanup_waiter:` CLEANUP-permit path
 * (opt_ctx = NULL, ARCX_COORD_LOCK_MAX_WAIT_MS). Returns with 0 locks and 0
 * permits held.
 *   - Prechecks: c == NULL or lock_max_wait_ms > ARCX_PLAT_WAIT_MAX_MS ->
 *     ARCX_COORD_STATUS_INVALID_ARG (no permit acquired).
 *   - Cancel precedence (T-CTX-10, V1E-M-03): check
 *     arcx_context_is_cancelled(opt_ctx) BEFORE CTX-C1 / deadline / clock.
 *   - CTX-C1: if opt_ctx != NULL && max_elapsed_ms > 0 && start_ns == 0 ->
 *     ARCX_COORD_STATUS_INTERNAL (NO latch_poison for caller bug; if
 *     arcx_context_get_limits() fails -> INTERNAL, no poison pre-registration).
 *   - Wait cap & `rem_ms` (V11-M-01): cap_ms = min(lock_max_wait_ms,
 *     ARCX_COORD_LOCK_MAX_WAIT_MS). Whenever `lock_max_wait_ms > 0`, capture
 *     `local_start_ns = monotonic_now_ns()` UNCONDITIONALLY once at entry for
 *     the local `elapsed_ms` / `rem_ms` budget (0 -> latch_poison + INTERNAL),
 *     and pass caller's original `start_ns` separately as `ctx_start_ns` to
 *     `lock_or_poison()` for `opt_ctx->limits.max_elapsed_ms` deadline checks!
 *     Clamp initial and retry `rem_ms` to cap_ms; if `local_elapsed_ms >= cap_ms`
 *     on retry, short-circuit without underflow (enter cleanup_waiter: if
 *     registered == 1, exit_rc = ARCX_COORD_STATUS_RESOURCE_LIMIT).
 *   - Real OS clock fault (now == 0 or now < start) -> latch_poison(c) +
 *     ARCX_COORD_STATUS_INTERNAL (if registered == 1, bypass cleanup_waiter:
 *     and retain zip_gate_waiters fail-closed).
 *   - `zip_gate_waiters == UINT32_MAX` overflow guard (checked BEFORE ++ while
 *     registered == 0): leave count unchanged, unlock (unlock != 0 ->
 *     latch_poison + INTERNAL), end_commit, return ARCX_COORD_STATUS_RESOURCE_LIMIT.
 *   - Runtime underflow guard (NOT assert — survives -DNDEBUG!): in both
 *     `pred == true` and `cleanup_waiter:`, if `registered && zip_gate_waiters == 0`,
 *     unlock (no retry), latch_poison(c), end_commit, return INTERNAL.
 *   - `map_lock_rc` for acquire retries:
 *       CANCELLED -> CANCELLED; DEADLINE / BUSY_TIMEOUT -> RESOURCE_LIMIT;
 *       NOT_ACTIVE -> INTERNAL (all 4 route to cleanup_waiter: if registered);
 *       CTX_START_MISSING -> INTERNAL (no poison);
 *       SLEEP_FAIL / CLOCK_FAIL -> latch_poison + INTERNAL (no cleanup_waiter:);
 *       POISONED / QUARANTINED / TRYLOCK_FAIL / INVALID_ARG -> INTERNAL.
 *   - Mid-loop begin_commit(0) returning ERR_COMMIT_OVERFLOW while
 *     registered == 1 -> fail-closed INTERNAL (retain count).
 *   - `pred == true` critical section: decrement waiters (if registered) AND
 *     set zip_gate_busy = 1 without early return; if unlock != 0 ->
 *     latch_poison (no retry), end_commit, return INTERNAL.
 *   - `cleanup_waiter:`: CLEANUP permit, opt_ctx = NULL, 5000 ms cap;
 *     SLEEP_FAIL/CLOCK_FAIL -> latch_poison before end_commit, INTERNAL;
 *     if unlock != 0 -> latch_poison (no retry, no inc_seq), end_commit,
 *     return INTERNAL.
 */
arcx_coord_status arcx_coord_zip_gate_acquire(
    struct arcx_backend_coordinator *c,
    const arcx_context *opt_ctx,
    uint64_t start_ns,
    uint32_t lock_max_wait_ms
);

/*
 * Releases the ZIP gate (`zip_gate_busy: 1 -> 0`) under a stack-scoped CLEANUP
 * permit: samples `waiters == 0` under zip_gate_mutex, unlocks (unlock != 0 ->
 * latch_poison, no inc_seq, end_commit, INTERNAL), increments zip_gate_seq
 * (and drain_seq if waiters == 0), then calls end_commit.
 *   - c == NULL -> ARCX_COORD_STATUS_INVALID_ARG.
 *   - lock_or_poison SLEEP_FAIL/CLOCK_FAIL -> latch_poison BEFORE end_commit,
 *     return ARCX_COORD_STATUS_INTERNAL.
 *   - Corruption guard (V1E-M-08): if `zip_gate_busy != 1u` (0 double release
 *     or >= 2 corruption) -> unlock (no retry), latch_poison(c), end_commit,
 *     return ARCX_COORD_STATUS_INTERNAL (no inc_seq).
 */
arcx_coord_status arcx_coord_zip_gate_release(
    struct arcx_backend_coordinator *c
);

/*
 * Performs one unlocked wait step on `sf_budget_seq` (no persistent waiter
 * counter). Always sets `*out_seq_changed = 0` on entry when non-NULL (stays
 * 0 on all error paths). Validates `c != NULL`, `out_seq_changed != NULL`, and
 * `slice_ms <= ARCX_COORD_WAIT_SLICE_MAX_MS` (else INVALID_ARG).
 * Order: cancel (CANCELLED) -> CTX-C1 (INTERNAL, no poison) -> deadline
 * (RESOURCE_LIMIT) -> real clock fault (latch_poison + INTERNAL) ->
 * wait_slice_ms(slice_ms) (fail -> latch_poison + INTERNAL) -> transient
 * begin_commit(c, 0, &p) (ANY non-OK — DRAINING/POISONED/QUARANTINED/
 * NOT_ACTIVE/COMMIT_OVERFLOW — returns ARCX_COORD_STATUS_INTERNAL) ->
 * read `sf_budget_seq != seen_seq` -> end_commit(c, &p, NULL).
 * Note: calling latch_poison(c) with 0 permits held relies on Option A
 * external lifecycle serialization.
 */
arcx_coord_status arcx_coord_sf_budget_wait_step(
    struct arcx_backend_coordinator *c,
    uint32_t seen_seq,
    const arcx_context *opt_ctx,
    uint64_t start_ns,
    uint32_t slice_ms,
    int *out_seq_changed
);

/*
 * Releases the Single-Flight slot matching `(cache_key_hash, start_epoch)`
 * (COND-02) under a stack-scoped CLEANUP permit. Increments sf_budget_seq
 * (and drain_seq if in_flight_count became 0 under cache_mutex).
 *   - NOTE: `cache_key_hash` alone is a Coordinator-internal / test key;
 *     8.4 Backend Manager MUST pair it with full key digest equality
 *     (hash-only equality is FORBIDDEN in production BM).
 *   - NOTE (V1E-L-04): paired `in_flight_acquire/register` prototype is
 *     intentionally deferred to 8.4 Backend Manager re-freeze.
 *   - c == NULL -> ARCX_COORD_STATUS_INVALID_ARG.
 *   - lock_or_poison SLEEP_FAIL/CLOCK_FAIL -> latch_poison BEFORE end_commit,
 *     return ARCX_COORD_STATUS_INTERNAL.
 *   - Invariant checks under cache_mutex BEFORE iterating (V1E-H-04):
 *     * `(in_flight_slots == NULL && in_flight_cap > 0u)` or
 *       `(in_flight_cap == 0u && in_flight_count > 0u)` -> unlock (no retry),
 *       latch_poison(c), end_commit, ARCX_COORD_STATUS_INTERNAL.
 *     * `in_flight_cap == 0u && in_flight_count == 0u` -> unlock, end_commit,
 *       ARCX_COORD_STATUS_OK (no-op, no inc_seq).
 *   - Clears ONLY the FIRST matching (`in_use == 1u` && `cache_key_hash` &&
 *     `start_epoch`) slot (`break;`, zeroing full slot) and decrements
 *     `in_flight_count` once. If matching slot found
 *     while `in_flight_count == 0u` -> corruption; unlock (no retry),
 *     latch_poison(c), end_commit, ARCX_COORD_STATUS_INTERNAL.
 *   - No matching slot (stale epoch / duplicate release) -> no-op, unlock,
 *     end_commit, OK (no inc_seq).
 *   - `unlock != 0` -> latch_poison(c) (no retry, no inc_seq), end_commit,
 *     ARCX_COORD_STATUS_INTERNAL.
 */
arcx_coord_status arcx_coord_in_flight_release(
    struct arcx_backend_coordinator *c,
    uint64_t cache_key_hash,
    uint64_t start_epoch
);

/*
 * Attempts cooperative BudgetPool reservation under a stack-scoped ACTIVE
 * permit (`cache_mutex`). Always writes `*out_acquired = 0` on entry when
 * non-NULL (stays 0 on all error/full paths).
 *   - c == NULL || out_acquired == NULL -> ARCX_COORD_STATUS_INVALID_ARG.
 *   - Check `opt_ctx` precedence (T-CTX-10): cancel (CANCELLED) -> CTX-C1
 *     (INTERNAL, NO poison) -> deadline (RESOURCE_LIMIT) -> real clock fault
 *     (latch_poison + INTERNAL).
 *   - `bytes == 0` (V1E-H-03): acquire transient ACTIVE permit via
 *     begin_commit(c, 0, &p) (rejects UNINIT/DRAINING/POISONING/POISONED/
 *     QUARANTINED/FINALIZING/DESTROYED without locking cache_mutex!), then
 *     end_commit(c, &p, NULL), set `*out_acquired = 1`, return OK.
 *   - `bytes > ARCX_COORD_PROBE_SINGLE_CAP_BYTES` -> ARCX_COORD_STATUS_RESOURCE_LIMIT.
 *   - Non-zero bytes lock budget: ARCX_COORD_LOCK_MAX_WAIT_MS (5000 ms).
 *     * BUSY_TIMEOUT / DEADLINE -> RESOURCE_LIMIT; CANCELLED -> CANCELLED;
 *       CTX_START_MISSING -> INTERNAL (NO poison);
 *       SLEEP_FAIL / CLOCK_FAIL -> latch_poison BEFORE end_commit, INTERNAL;
 *       other lock failure -> INTERNAL.
 *   - Overflow guard: `bytes > UINT64_MAX - active_probe_budget_bytes` ->
 *     unlock, end_commit, ARCX_COORD_STATUS_RESOURCE_LIMIT.
 *   - Global cap: `active + bytes > ARCX_COORD_PROBE_GLOBAL_CAP_BYTES` ->
 *     `*out_acquired = 0`, unlock, end_commit, ARCX_COORD_STATUS_OK (caller
 *     may wait via arcx_coord_sf_budget_wait_step; NOT REJECTED_RESOURCE_LIMIT).
 *   - Success: add `bytes`, unlock; if `unlock != 0` -> reset `*out_acquired = 0`,
 *     latch_poison(c) (no retry), end_commit, return INTERNAL; else set
 *     `*out_acquired = 1`, end_commit, return ARCX_COORD_STATUS_OK.
 */
arcx_coord_status arcx_coord_budget_try_reserve(
    struct arcx_backend_coordinator *c,
    uint64_t bytes,
    const arcx_context *opt_ctx,
    uint64_t ctx_start_ns,
    int *out_acquired
);

/*
 * Returns `bytes` to `active_probe_budget_bytes` under a stack-scoped CLEANUP
 * permit. Increments sf_budget_seq (and drain_seq if budget became 0 under
 * cache_mutex).
 *   - c == NULL -> ARCX_COORD_STATUS_INVALID_ARG.
 *   - `bytes == 0` -> no-op, ARCX_COORD_STATUS_OK (no lock, no inc_seq).
 *   - lock_or_poison SLEEP_FAIL/CLOCK_FAIL -> latch_poison BEFORE end_commit,
 *     return ARCX_COORD_STATUS_INTERNAL.
 *   - Underflow guard: `bytes > active_probe_budget_bytes` -> leave balance
 *     unchanged, unlock (no retry), latch_poison(c), end_commit, INTERNAL.
 *   - `unlock != 0` -> latch_poison(c) (no retry, no inc_seq), end_commit,
 *     ARCX_COORD_STATUS_INTERNAL.
 */
arcx_coord_status arcx_coord_budget_release(
    struct arcx_backend_coordinator *c,
    uint64_t bytes
);

/* --------------------------------------------------------------------------
 * 11. Internal Deterministic Test Hooks & Observable Getters
 *     (Strictly ARCX_INTERNAL_TESTS only; NEVER in production ABI.)
 * -------------------------------------------------------------------------- */

#if defined(ARCX_INTERNAL_TESTS)

typedef void (*arcx_coord_pause_fn)(
    arcx_coord_pause_point point,
    struct arcx_backend_coordinator *c,
    void *user_data
);

/*
 * Role/phase-aware fault wrapper around Coordinator init/destroy calls
 * (tags CACHE/ZIP role, Shutdown vs Reset init vs rollback phase, and ordinal
 * without bypassing platform.h wrapper rollback/diagnostic logic).
 * Return non-zero to inject a synthetic outcome via *out_rc, *out_domain, *out_os_code.
 */
typedef int (*arcx_coord_mutex_fault_fn)(
    arcx_coord_mutex_role role,
    arcx_coord_fault_phase phase,
    uint32_t call_ordinal,
    int *out_rc,
    arcx_os_error_domain *out_domain,
    int64_t *out_os_code,
    void *user_data
);

/*
 * Thread-scoped monotonic clock override (13-SD-W1): installed per-thread in
 * TLS so advancing a Waiter's deadline never perturbs Shutdown's 5000 ms clock.
 */
typedef uint64_t (*arcx_coord_thread_clock_fn)(void *user_data);

/*
 * Hook registration contract (tests only):
 *   - pause / destroy_order / mutex_fault hooks MUST be installed and cleared
 *     during single-threaded setup/teardown (or externally synchronized) before
 *     spawning worker threads.
 *   - thread_clock hook is stored in ARCX_THREAD_LOCAL per-thread storage
 *     and overrides `arcx_plat_monotonic_now_ns()` ONLY for Coordinator calls
 *     on that thread when non-NULL (never mutates the process-global hook in
 *     platform.h:219).
 *   - seed_state_for_test (single-threaded setup only, V1E-L-02/V11-L-05b):
 *     when `set_cache_domain` is set and `c->in_flight_slots != NULL` and
 *     `seed_slot_count > 0`, requires `seed_slots != NULL &&
 *     seed_slot_count <= c->in_flight_cap` (otherwise no slot copy occurs);
 *     copies `[0..seed_slot_count-1]` and zeroes tail
 *     `[seed_slot_count..in_flight_cap-1]`. NEVER lock mutexes whose
 *     `initialized` flag was forced by `set_mutex_flags` without a matching
 *     real `arcx_plat_mutex_init()`.
 */
void arcx_coord_set_pause_hook_for_test(arcx_coord_pause_fn fn, void *user_data);
void arcx_coord_set_destroy_order_hook_for_test(arcx_coord_destroy_order order);
void arcx_coord_set_mutex_fault_hook_for_test(arcx_coord_mutex_fault_fn fn, void *user_data);
void arcx_coord_set_thread_clock_hook_for_test(arcx_coord_thread_clock_fn fn, void *user_data);
void arcx_coord_seed_state_for_test(
    struct arcx_backend_coordinator *c,
    const arcx_coord_seed_state *seed
);

/* Observable state & diagnostic getters (never read raw atomic fields in tests). */
arcx_coord_state arcx_coord_get_state_for_test(struct arcx_backend_coordinator *c);
uint32_t arcx_coord_get_commits_for_test(struct arcx_backend_coordinator *c);
void arcx_coord_get_seq_values_for_test(
    struct arcx_backend_coordinator *c,
    uint32_t *out_sf_budget,
    uint32_t *out_zip_gate,
    uint32_t *out_drain
);
arcx_coord_quarantine_reason arcx_coord_get_quarantine_reason_for_test(
    struct arcx_backend_coordinator *c
);
void arcx_coord_get_mutex_status_for_test(
    const struct arcx_backend_coordinator *c,
    uint8_t *out_cache_init,
    arcx_mutex_life *out_cache_life,
    uint8_t *out_zip_init,
    arcx_mutex_life *out_zip_life
);
uint32_t arcx_coord_get_zip_gate_waiters_for_test(
    const struct arcx_backend_coordinator *c
);
void arcx_coord_get_destroy_diags_for_test(
    const struct arcx_backend_coordinator *c,
    arcx_coord_destroy_diag *out_cache,
    arcx_coord_destroy_diag *out_zip
);
void arcx_coord_get_reset_diag_for_test(
    const struct arcx_backend_coordinator *c,
    arcx_coord_reset_diag *out_diag
);
void arcx_coord_reset_test_counters_for_test(struct arcx_backend_coordinator *c);
void arcx_coord_reset_waiter_deltas_for_test(struct arcx_backend_coordinator *c);
void arcx_coord_get_test_counters_for_test(
    struct arcx_backend_coordinator *c,
    arcx_coord_test_counters *out
);

#endif /* ARCX_INTERNAL_TESTS */

#endif /* ARCX_COORD_INTERNAL_H */
