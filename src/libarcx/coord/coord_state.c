/*
 * ARCX P1-03-02 Coordinator Layer 1 — State Machine, Permits & Poison-Aware Lock.
 *
 * Implements the frozen v1.1 contract in coord/coord_internal.h §8 & §11 plus
 * the shared cross-TU internal helpers used by coord_shutdown.c and coord_waiter.c.
 *
 * Portability & hygiene rules:
 *   - Strictly ISO C11; zero OS-specific conditional branches.
 *   - Zero condition variables; zero blocking mutex acquisition calls.
 *   - Zero direct atomic member accesses (arcx_plat_atomic_u32_* only).
 *   - SOLE reader and writer of `coord_ctrl` and `quarantine_reason`.
 *   - Zero Coordinator memory access after a succeeding end_commit CAS.
 */

#include "coord/coord_internal.h"

#include <string.h>

/* --------------------------------------------------------------------------
 * Shared Cross-TU Internal Helper Prototypes
 * -------------------------------------------------------------------------- */

uint64_t arcx_coord_now_ns_internal(void);

#if defined(ARCX_INTERNAL_TESTS)
void arcx_coord_fire_pause_internal(
    arcx_coord_pause_point point,
    struct arcx_backend_coordinator *c
);
arcx_coord_destroy_order arcx_coord_get_destroy_order_internal(void);
int arcx_coord_maybe_mutex_fault_internal(
    arcx_coord_mutex_role role,
    arcx_coord_fault_phase phase,
    uint32_t call_ordinal,
    int *out_rc,
    arcx_os_error_domain *out_domain,
    int64_t *out_os_code
);
void arcx_coord_test_cnt_inc_internal(arcx_plat_atomic_u32 *field);
void arcx_coord_test_cnt_store_rc_internal(
    arcx_plat_atomic_u32 *field,
    int32_t rc
);
#endif /* ARCX_INTERNAL_TESTS */

/* --------------------------------------------------------------------------
 * Private Helpers
 * -------------------------------------------------------------------------- */

static void arcx_coord_u32_store_cas_seq(
    arcx_plat_atomic_u32 *field,
    uint32_t desired
) {
    uint32_t expected = arcx_plat_atomic_u32_load_seq(field);
    while (!arcx_plat_atomic_u32_cas_seq(field, &expected, desired)) {
        /* Retry with updated expected value from failed strong CAS. */
    }
}

static arcx_coord_ctrl_status arcx_coord_state_precondition_err(
    arcx_coord_state st
) {
    switch (st) {
        case ARCX_COORD_POISONING:
        case ARCX_COORD_POISONED:
            return ARCX_COORD_CTRL_ERR_POISONED;
        case ARCX_COORD_QUARANTINED:
            return ARCX_COORD_CTRL_ERR_QUARANTINED;
        case ARCX_COORD_UNINIT:
        case ARCX_COORD_ACTIVE:
        case ARCX_COORD_DRAINING:
        case ARCX_COORD_DESTROYED:
        case ARCX_COORD_FINALIZING:
        default:
            return ARCX_COORD_CTRL_ERR_NOT_ACTIVE;
    }
}

static arcx_coord_lock_status arcx_coord_check_lock_elig(
    struct arcx_backend_coordinator *c,
    const arcx_coord_commit_permit *held_permit
) {
    arcx_coord_state st = (arcx_coord_state)ARCX_COORD_GET_STATE(
        arcx_plat_atomic_u32_load_seq(&c->coord_ctrl)
    );
    switch (st) {
        case ARCX_COORD_ACTIVE:
            return ARCX_COORD_LOCK_OK;
        case ARCX_COORD_DRAINING:
            return (held_permit->kind == (uint8_t)ARCX_COORD_PERMIT_CLEANUP)
                ? ARCX_COORD_LOCK_OK
                : ARCX_COORD_LOCK_ERR_NOT_ACTIVE;
        case ARCX_COORD_POISONING:
        case ARCX_COORD_POISONED:
            return ARCX_COORD_LOCK_ERR_POISONED;
        case ARCX_COORD_QUARANTINED:
            return ARCX_COORD_LOCK_ERR_QUARANTINED;
        case ARCX_COORD_UNINIT:
        case ARCX_COORD_DESTROYED:
        case ARCX_COORD_FINALIZING:
        default:
            return ARCX_COORD_LOCK_ERR_NOT_ACTIVE;
    }
}

/* --------------------------------------------------------------------------
 * Internal Test Hook Storage (ARCX_INTERNAL_TESTS ONLY)
 * Written only during single-threaded test setup/teardown per §11 contract.
 * Thread clock hook is stored in ARCX_THREAD_LOCAL TLS per 13-SD-W1.
 * -------------------------------------------------------------------------- */

#if defined(ARCX_INTERNAL_TESTS)

static arcx_coord_pause_fn g_coord_pause_hook = NULL;
static void *g_coord_pause_user_data = NULL;
static arcx_coord_destroy_order g_coord_destroy_order =
    ARCX_COORD_DESTROY_ORDER_CACHE_FIRST;
static arcx_coord_mutex_fault_fn g_coord_mutex_fault_hook = NULL;
static void *g_coord_mutex_fault_user_data = NULL;
static arcx_plat_atomic_u32 g_coord_fault_ordinals[3][3];

static ARCX_THREAD_LOCAL arcx_coord_thread_clock_fn g_coord_thread_clock_hook = NULL;
static ARCX_THREAD_LOCAL void *g_coord_thread_clock_user_data = NULL;

static int32_t arcx_coord_bits_to_i32(uint32_t bits) {
    int32_t out = 0;
    memcpy(&out, &bits, sizeof(out));
    return out;
}

#endif /* ARCX_INTERNAL_TESTS */

/* --------------------------------------------------------------------------
 * Shared Cross-TU Internal Helpers
 * -------------------------------------------------------------------------- */

uint64_t arcx_coord_now_ns_internal(void) {
#if defined(ARCX_INTERNAL_TESTS)
    if (g_coord_thread_clock_hook != NULL) {
        return g_coord_thread_clock_hook(g_coord_thread_clock_user_data);
    }
#endif
    return arcx_plat_monotonic_now_ns();
}

#if defined(ARCX_INTERNAL_TESTS)

void arcx_coord_fire_pause_internal(
    arcx_coord_pause_point point,
    struct arcx_backend_coordinator *c
) {
    if (g_coord_pause_hook != NULL) {
        g_coord_pause_hook(point, c, g_coord_pause_user_data);
    }
}

arcx_coord_destroy_order arcx_coord_get_destroy_order_internal(void) {
    return g_coord_destroy_order;
}

int arcx_coord_maybe_mutex_fault_internal(
    arcx_coord_mutex_role role,
    arcx_coord_fault_phase phase,
    uint32_t call_ordinal,
    int *out_rc,
    arcx_os_error_domain *out_domain,
    int64_t *out_os_code
) {
    uint32_t ordinal = call_ordinal;
    if ((uint32_t)role < 3u && (uint32_t)phase < 3u) {
        /* E-M-01: monotonic per-(role, phase) ordinal starting at 0. */
        uint32_t next_ord = arcx_plat_atomic_u32_inc_seq(&g_coord_fault_ordinals[role][phase]);
        ordinal = next_ord - 1u;
    }
    if (g_coord_mutex_fault_hook != NULL) {
        return g_coord_mutex_fault_hook(
            role,
            phase,
            ordinal,
            out_rc,
            out_domain,
            out_os_code,
            g_coord_mutex_fault_user_data
        );
    }
    return 0;
}

void arcx_coord_test_cnt_inc_internal(arcx_plat_atomic_u32 *field) {
    if (field != NULL) {
        (void)arcx_plat_atomic_u32_inc_seq(field);
    }
}

void arcx_coord_test_cnt_store_rc_internal(
    arcx_plat_atomic_u32 *field,
    int32_t rc
) {
    uint32_t bits = 0u;
    if (field == NULL) {
        return;
    }
    memcpy(&bits, &rc, sizeof(bits));
    arcx_coord_u32_store_cas_seq(field, bits);
}

#endif /* ARCX_INTERNAL_TESTS */

/* --------------------------------------------------------------------------
 * Layer 1 Implementation — coord_internal.h §8
 * -------------------------------------------------------------------------- */

arcx_coord_ctrl_status arcx_coord_get_ctrl_snapshot(
    struct arcx_backend_coordinator *c,
    arcx_coord_state *out_state,
    uint32_t *out_commits
) {
    uint32_t val = 0u;
    if (c == NULL) {
        return ARCX_COORD_CTRL_ERR_INVALID_ARG;
    }
    val = arcx_plat_atomic_u32_load_seq(&c->coord_ctrl);
    if (out_state != NULL) {
        *out_state = (arcx_coord_state)ARCX_COORD_GET_STATE(val);
    }
    if (out_commits != NULL) {
        *out_commits = ARCX_COORD_GET_COMMITS(val);
    }
    return ARCX_COORD_CTRL_OK;
}

arcx_coord_ctrl_status arcx_coord_latch_quarantine_reason(
    struct arcx_backend_coordinator *c,
    arcx_coord_quarantine_reason reason
) {
    uint32_t r = (uint32_t)reason;
    uint32_t expected = (uint32_t)ARCX_COORD_QREASON_NONE;
    if (c == NULL) {
        return ARCX_COORD_CTRL_ERR_INVALID_ARG;
    }
    if (r == (uint32_t)ARCX_COORD_QREASON_NONE ||
        r > (uint32_t)ARCX_COORD_QREASON_RESET_REINIT_FAILED) {
        return ARCX_COORD_CTRL_ERR_INVALID_ARG;
    }
    if (arcx_plat_atomic_u32_cas_seq(&c->quarantine_reason, &expected, r)) {
        return ARCX_COORD_CTRL_OK;
    }
    return ARCX_COORD_CTRL_ERR_ALREADY_STATE;
}

arcx_coord_quarantine_reason arcx_coord_get_quarantine_reason(
    struct arcx_backend_coordinator *c
) {
    uint32_t val = 0u;
    if (c == NULL) {
        return ARCX_COORD_QREASON_NONE;
    }
    val = arcx_plat_atomic_u32_load_seq(&c->quarantine_reason);
    if (val > (uint32_t)ARCX_COORD_QREASON_RESET_REINIT_FAILED) {
        return ARCX_COORD_QREASON_NONE;
    }
    return (arcx_coord_quarantine_reason)val;
}

arcx_coord_ctrl_status arcx_coord_permit_validate(
    const struct arcx_backend_coordinator *c,
    const arcx_coord_commit_permit *permit
) {
    if (c == NULL) {
        return ARCX_COORD_CTRL_ERR_INVALID_ARG;
    }
    if (permit == NULL || permit->active != 1u || permit->owner != c) {
        return ARCX_COORD_CTRL_ERR_INVALID_PERMIT;
    }
    if (permit->kind != (uint8_t)ARCX_COORD_PERMIT_ACTIVE &&
        permit->kind != (uint8_t)ARCX_COORD_PERMIT_CLEANUP) {
        return ARCX_COORD_CTRL_ERR_INVALID_PERMIT;
    }
#if !defined(NDEBUG)
    {
        uint64_t uid = arcx_plat_current_thread_uid();
        if (uid == 0u ||
            permit->debug_thread_uid == 0u ||
            permit->debug_thread_uid != uid) {
            return ARCX_COORD_CTRL_ERR_INVALID_PERMIT;
        }
    }
#endif
    return ARCX_COORD_CTRL_OK;
}

arcx_coord_ctrl_status arcx_coord_init_activate(
    struct arcx_backend_coordinator *c
) {
    uint32_t expected = ARCX_COORD_PACK(ARCX_COORD_UNINIT, 0u);
    uint32_t desired = ARCX_COORD_PACK(ARCX_COORD_ACTIVE, 0u);
    if (c == NULL) {
        return ARCX_COORD_CTRL_ERR_INVALID_ARG;
    }
    if (c->cache_mutex.initialized != 1u ||
        c->cache_life != ARCX_MUTEX_LIFE_LIVE ||
        c->zip_gate_mutex.initialized != 1u ||
        c->zip_gate_life != ARCX_MUTEX_LIFE_LIVE) {
        return ARCX_COORD_CTRL_ERR_NOT_ACTIVE;
    }
    if (arcx_plat_atomic_u32_cas_seq(&c->coord_ctrl, &expected, desired)) {
        return ARCX_COORD_CTRL_OK;
    }
    return arcx_coord_state_precondition_err(
        (arcx_coord_state)ARCX_COORD_GET_STATE(expected)
    );
}

arcx_coord_ctrl_status arcx_coord_begin_commit(
    struct arcx_backend_coordinator *c,
    int allow_draining,
    arcx_coord_commit_permit *out_permit
) {
    const uint8_t kind = (allow_draining != 0)
        ? (uint8_t)ARCX_COORD_PERMIT_CLEANUP
        : (uint8_t)ARCX_COORD_PERMIT_ACTIVE;
    uint32_t expected = 0u;
#if !defined(NDEBUG)
    uint64_t cached_uid = 0u;
    int uid_checked = 0;
#endif

    /* Check order 1: c == NULL (zero clobber). */
    if (c == NULL) {
        return ARCX_COORD_CTRL_ERR_INVALID_ARG;
    }
    /* Check order 2: out_permit == NULL. */
    if (out_permit == NULL) {
        return ARCX_COORD_CTRL_ERR_INVALID_PERMIT;
    }
    /* Check order 3: out_permit->active != 0 (no clobber). */
    if (out_permit->active != 0u) {
        return ARCX_COORD_CTRL_ERR_INVALID_PERMIT;
    }

    expected = arcx_plat_atomic_u32_load_seq(&c->coord_ctrl);
    for (;;) {
        arcx_coord_state st = (arcx_coord_state)ARCX_COORD_GET_STATE(expected);
        uint32_t cnt = ARCX_COORD_GET_COMMITS(expected);
        uint32_t desired = 0u;

        /* Check order 4: state eligibility. */
        switch (st) {
            case ARCX_COORD_ACTIVE:
                break;
            case ARCX_COORD_DRAINING:
                if (allow_draining == 0) {
                    memset(out_permit, 0, sizeof(*out_permit));
                    return ARCX_COORD_CTRL_ERR_DRAINING;
                }
                break;
            case ARCX_COORD_POISONING:
            case ARCX_COORD_POISONED:
                memset(out_permit, 0, sizeof(*out_permit));
                return ARCX_COORD_CTRL_ERR_POISONED;
            case ARCX_COORD_QUARANTINED:
                memset(out_permit, 0, sizeof(*out_permit));
                return ARCX_COORD_CTRL_ERR_QUARANTINED;
            case ARCX_COORD_UNINIT:
            case ARCX_COORD_DESTROYED:
            case ARCX_COORD_FINALIZING:
            default:
                memset(out_permit, 0, sizeof(*out_permit));
                return ARCX_COORD_CTRL_ERR_NOT_ACTIVE;
        }

        /* Check order 5: commit count overflow guard. */
        if (cnt >= ARCX_COORD_ACTIVE_COMMITS_MAX) {
            memset(out_permit, 0, sizeof(*out_permit));
            return ARCX_COORD_CTRL_ERR_COMMIT_OVERFLOW;
        }

#if !defined(NDEBUG)
        /* Check order 6: Debug thread UID fail-closed check (no CAS on 0). */
        if (!uid_checked) {
            cached_uid = arcx_plat_current_thread_uid();
            uid_checked = 1;
        }
        if (cached_uid == 0u) {
            memset(out_permit, 0, sizeof(*out_permit));
            return ARCX_COORD_CTRL_ERR_INVALID_PERMIT;
        }
#endif

        desired = ARCX_COORD_PACK(st, cnt + 1u);
        if (arcx_plat_atomic_u32_cas_seq(&c->coord_ctrl, &expected, desired)) {
            memset(out_permit, 0, sizeof(*out_permit));
            out_permit->owner = c;
            out_permit->active = 1u;
            out_permit->kind = kind;
#if !defined(NDEBUG)
            out_permit->debug_thread_uid = cached_uid;
#endif
            return ARCX_COORD_CTRL_OK;
        }
    }
}

arcx_coord_ctrl_status arcx_coord_end_commit(
    struct arcx_backend_coordinator *c,
    arcx_coord_commit_permit *permit,
    arcx_coord_state *out_post_state
) {
    arcx_coord_ctrl_status vrc = ARCX_COORD_CTRL_OK;
    uint32_t expected = 0u;

    if (c == NULL) {
        return ARCX_COORD_CTRL_ERR_INVALID_ARG;
    }

    /* Validate strictly BEFORE clearing (owner != c MUST NOT clear active). */
    vrc = arcx_coord_permit_validate(c, permit);
    if (vrc != ARCX_COORD_CTRL_OK) {
        return vrc;
    }

    /* Clear all permit fields strictly BEFORE entering the strong CAS loop. */
    memset(permit, 0, sizeof(*permit));

#if defined(ARCX_INTERNAL_TESTS)
    arcx_coord_fire_pause_internal(ARCX_COORD_PAUSE_BEFORE_END_COMMIT, c);
#endif

    expected = arcx_plat_atomic_u32_load_seq(&c->coord_ctrl);
    for (;;) {
        arcx_coord_state st = (arcx_coord_state)ARCX_COORD_GET_STATE(expected);
        uint32_t cnt = ARCX_COORD_GET_COMMITS(expected);
        uint32_t next_cnt = 0u;
        arcx_coord_state next_st = st;
        uint32_t desired = 0u;

        if (cnt == 0u ||
            (st != ARCX_COORD_ACTIVE &&
             st != ARCX_COORD_DRAINING &&
             st != ARCX_COORD_POISONING &&
             st != ARCX_COORD_QUARANTINED)) {
            (void)arcx_coord_latch_poison(c);
            return ARCX_COORD_CTRL_ERR_UNDERFLOW;
        }

        next_cnt = cnt - 1u;
        if (st == ARCX_COORD_POISONING && next_cnt == 0u) {
            next_st = ARCX_COORD_POISONED;
        }
        desired = ARCX_COORD_PACK(next_st, next_cnt);
        if (arcx_plat_atomic_u32_cas_seq(&c->coord_ctrl, &expected, desired)) {
            /*
             * Succeeding cas_seq above IS strictly the last memory access to c.
             * Populate optional *out_post_state from local next_st only.
             */
            if (out_post_state != NULL) {
                *out_post_state = next_st;
            }
            return ARCX_COORD_CTRL_OK;
        }
    }
}

arcx_coord_ctrl_status arcx_coord_latch_poison(
    struct arcx_backend_coordinator *c
) {
    uint32_t expected = 0u;
    arcx_coord_ctrl_status rc = ARCX_COORD_CTRL_OK;

    if (c == NULL) {
        return ARCX_COORD_CTRL_ERR_INVALID_ARG;
    }

#if defined(ARCX_INTERNAL_TESTS)
    arcx_coord_fire_pause_internal(ARCX_COORD_PAUSE_BEFORE_LATCH_POISON, c);
#endif

    expected = arcx_plat_atomic_u32_load_seq(&c->coord_ctrl);
    for (;;) {
        arcx_coord_state st = (arcx_coord_state)ARCX_COORD_GET_STATE(expected);
        uint32_t cnt = ARCX_COORD_GET_COMMITS(expected);

        if (st == ARCX_COORD_ACTIVE || st == ARCX_COORD_DRAINING) {
            arcx_coord_state next_st = (cnt > 0u)
                ? ARCX_COORD_POISONING
                : ARCX_COORD_POISONED;
            uint32_t desired = ARCX_COORD_PACK(next_st, cnt);
            if (arcx_plat_atomic_u32_cas_seq(&c->coord_ctrl, &expected, desired)) {
                rc = ARCX_COORD_CTRL_OK;
                break;
            }
            continue;
        }
        if (st == ARCX_COORD_POISONING ||
            st == ARCX_COORD_POISONED ||
            st == ARCX_COORD_QUARANTINED ||
            st == ARCX_COORD_FINALIZING) {
            rc = ARCX_COORD_CTRL_ERR_ALREADY_STATE;
            break;
        }
        rc = ARCX_COORD_CTRL_ERR_NOT_ACTIVE;
        break;
    }

#if defined(ARCX_INTERNAL_TESTS)
    arcx_coord_test_cnt_store_rc_internal(
        &c->test_cnt.last_latch_poison_rc_bits,
        (int32_t)rc
    );
#endif
    return rc;
}

arcx_coord_ctrl_status arcx_coord_publish_gate(
    struct arcx_backend_coordinator *c
) {
    arcx_coord_state st = ARCX_COORD_UNINIT;
    arcx_coord_ctrl_status rc = ARCX_COORD_CTRL_ERR_NOT_ACTIVE;

    if (c == NULL) {
        return ARCX_COORD_CTRL_ERR_INVALID_ARG;
    }

    st = (arcx_coord_state)ARCX_COORD_GET_STATE(
        arcx_plat_atomic_u32_load_seq(&c->coord_ctrl)
    );
    switch (st) {
        case ARCX_COORD_ACTIVE:
            rc = ARCX_COORD_CTRL_OK;
            break;
        case ARCX_COORD_DRAINING:
            rc = ARCX_COORD_CTRL_ERR_DRAINING;
            break;
        case ARCX_COORD_POISONING:
        case ARCX_COORD_POISONED:
            rc = ARCX_COORD_CTRL_ERR_POISONED;
            break;
        case ARCX_COORD_QUARANTINED:
            rc = ARCX_COORD_CTRL_ERR_QUARANTINED;
            break;
        case ARCX_COORD_UNINIT:
        case ARCX_COORD_DESTROYED:
        case ARCX_COORD_FINALIZING:
        default:
            rc = ARCX_COORD_CTRL_ERR_NOT_ACTIVE;
            break;
    }

#if defined(ARCX_INTERNAL_TESTS)
    arcx_coord_fire_pause_internal(ARCX_COORD_PAUSE_AFTER_PUBLISH_GATE, c);
#endif
    return rc;
}

arcx_coord_ctrl_status arcx_coord_begin_drain(
    struct arcx_backend_coordinator *c
) {
    uint32_t expected = 0u;
    if (c == NULL) {
        return ARCX_COORD_CTRL_ERR_INVALID_ARG;
    }
    expected = arcx_plat_atomic_u32_load_seq(&c->coord_ctrl);
    for (;;) {
        arcx_coord_state st = (arcx_coord_state)ARCX_COORD_GET_STATE(expected);
        uint32_t cnt = ARCX_COORD_GET_COMMITS(expected);

        if (st == ARCX_COORD_ACTIVE) {
            uint32_t desired = ARCX_COORD_PACK(ARCX_COORD_DRAINING, cnt);
            if (arcx_plat_atomic_u32_cas_seq(&c->coord_ctrl, &expected, desired)) {
                return ARCX_COORD_CTRL_OK;
            }
            continue;
        }
        if (st == ARCX_COORD_DRAINING) {
            return ARCX_COORD_CTRL_ERR_DRAINING;
        }
        if (st == ARCX_COORD_POISONING || st == ARCX_COORD_POISONED) {
            return ARCX_COORD_CTRL_ERR_POISONED;
        }
        if (st == ARCX_COORD_QUARANTINED) {
            return ARCX_COORD_CTRL_ERR_QUARANTINED;
        }
        return ARCX_COORD_CTRL_ERR_NOT_ACTIVE;
    }
}

arcx_coord_ctrl_status arcx_coord_try_quarantine(
    struct arcx_backend_coordinator *c
) {
    uint32_t expected = 0u;
    arcx_coord_ctrl_status rc = ARCX_COORD_CTRL_OK;

    if (c == NULL) {
        return ARCX_COORD_CTRL_ERR_INVALID_ARG;
    }

#if defined(ARCX_INTERNAL_TESTS)
    arcx_coord_fire_pause_internal(ARCX_COORD_PAUSE_BEFORE_TRY_QUARANTINE, c);
#endif

    expected = arcx_plat_atomic_u32_load_seq(&c->coord_ctrl);
    for (;;) {
        arcx_coord_state st = (arcx_coord_state)ARCX_COORD_GET_STATE(expected);
        uint32_t cnt = ARCX_COORD_GET_COMMITS(expected);

        if (st == ARCX_COORD_DRAINING) {
            uint32_t desired = ARCX_COORD_PACK(ARCX_COORD_QUARANTINED, cnt);
            if (arcx_plat_atomic_u32_cas_seq(&c->coord_ctrl, &expected, desired)) {
                rc = ARCX_COORD_CTRL_OK;
                break;
            }
            continue;
        }
        if (st == ARCX_COORD_POISONING ||
            st == ARCX_COORD_POISONED ||
            st == ARCX_COORD_QUARANTINED ||
            st == ARCX_COORD_FINALIZING) {
            rc = ARCX_COORD_CTRL_ERR_ALREADY_STATE;
            break;
        }
        rc = ARCX_COORD_CTRL_ERR_NOT_ACTIVE;
        break;
    }

#if defined(ARCX_INTERNAL_TESTS)
    arcx_coord_test_cnt_inc_internal(&c->test_cnt.try_quarantine_count);
    arcx_coord_test_cnt_store_rc_internal(
        &c->test_cnt.last_try_quarantine_rc_bits,
        (int32_t)rc
    );
#endif
    return rc;
}

arcx_coord_ctrl_status arcx_coord_begin_finalize(
    struct arcx_backend_coordinator *c
) {
    uint32_t expected = ARCX_COORD_PACK(ARCX_COORD_DRAINING, 0u);
    uint32_t desired = ARCX_COORD_PACK(ARCX_COORD_FINALIZING, 0u);

    if (c == NULL) {
        return ARCX_COORD_CTRL_ERR_INVALID_ARG;
    }

#if defined(ARCX_INTERNAL_TESTS)
    arcx_coord_fire_pause_internal(ARCX_COORD_PAUSE_BEFORE_BEGIN_FINALIZE, c);
#endif

    if (arcx_plat_atomic_u32_cas_seq(&c->coord_ctrl, &expected, desired)) {
        return ARCX_COORD_CTRL_OK;
    }
    return arcx_coord_state_precondition_err(
        (arcx_coord_state)ARCX_COORD_GET_STATE(expected)
    );
}

arcx_coord_ctrl_status arcx_coord_finish_finalize(
    struct arcx_backend_coordinator *c,
    int all_native_destroyed_ok
) {
    arcx_coord_state target = (all_native_destroyed_ok != 0)
        ? ARCX_COORD_DESTROYED
        : ARCX_COORD_QUARANTINED;
    uint32_t expected = ARCX_COORD_PACK(ARCX_COORD_FINALIZING, 0u);
    uint32_t desired = ARCX_COORD_PACK(target, 0u);

    if (c == NULL) {
        return ARCX_COORD_CTRL_ERR_INVALID_ARG;
    }
    if (all_native_destroyed_ok == 0 &&
        arcx_coord_get_quarantine_reason(c) == ARCX_COORD_QREASON_NONE) {
        return ARCX_COORD_CTRL_ERR_NOT_ACTIVE;
    }

#if defined(ARCX_INTERNAL_TESTS)
    arcx_coord_fire_pause_internal(ARCX_COORD_PAUSE_BEFORE_FINISH_FINALIZE, c);
#endif

    if (arcx_plat_atomic_u32_cas_seq(&c->coord_ctrl, &expected, desired)) {
        return ARCX_COORD_CTRL_OK;
    }
    return arcx_coord_state_precondition_err(
        (arcx_coord_state)ARCX_COORD_GET_STATE(expected)
    );
}

arcx_coord_ctrl_status arcx_coord_reset_commit_uninit(
    struct arcx_backend_coordinator *c
) {
    const uint32_t destroyed_zero = ARCX_COORD_PACK(ARCX_COORD_DESTROYED, 0u);
    const uint32_t uninit_zero = ARCX_COORD_PACK(ARCX_COORD_UNINIT, 0u);
    uint32_t expected = 0u;

    if (c == NULL) {
        return ARCX_COORD_CTRL_ERR_INVALID_ARG;
    }
    expected = arcx_plat_atomic_u32_load_seq(&c->coord_ctrl);
    if (expected != destroyed_zero) {
        return arcx_coord_state_precondition_err(
            (arcx_coord_state)ARCX_COORD_GET_STATE(expected)
        );
    }

    /* Clear quarantine_reason via cas_seq strictly BEFORE state CAS. */
    arcx_coord_u32_store_cas_seq(
        &c->quarantine_reason,
        (uint32_t)ARCX_COORD_QREASON_NONE
    );

    expected = destroyed_zero;
    if (arcx_plat_atomic_u32_cas_seq(&c->coord_ctrl, &expected, uninit_zero)) {
        return ARCX_COORD_CTRL_OK;
    }
    return arcx_coord_state_precondition_err(
        (arcx_coord_state)ARCX_COORD_GET_STATE(expected)
    );
}

arcx_coord_ctrl_status arcx_coord_reset_commit_quarantine(
    struct arcx_backend_coordinator *c,
    arcx_coord_quarantine_reason reason
) {
    const uint32_t destroyed_zero = ARCX_COORD_PACK(ARCX_COORD_DESTROYED, 0u);
    const uint32_t quarantined_zero = ARCX_COORD_PACK(ARCX_COORD_QUARANTINED, 0u);
    uint32_t r = (uint32_t)reason;
    uint32_t expected = 0u;

    if (c == NULL) {
        return ARCX_COORD_CTRL_ERR_INVALID_ARG;
    }
    if (r == (uint32_t)ARCX_COORD_QREASON_NONE ||
        r > (uint32_t)ARCX_COORD_QREASON_RESET_REINIT_FAILED) {
        return ARCX_COORD_CTRL_ERR_INVALID_ARG;
    }

    /* Verify (DESTROYED, 0) FIRST with zero writes on mismatch. */
    expected = arcx_plat_atomic_u32_load_seq(&c->coord_ctrl);
    if (expected != destroyed_zero) {
        return arcx_coord_state_precondition_err(
            (arcx_coord_state)ARCX_COORD_GET_STATE(expected)
        );
    }

    /* Write-once CAS(NONE -> reason); preserves first latched reason if set. */
    (void)arcx_coord_latch_quarantine_reason(c, reason);

    expected = destroyed_zero;
    if (arcx_plat_atomic_u32_cas_seq(&c->coord_ctrl, &expected, quarantined_zero)) {
        return ARCX_COORD_CTRL_OK;
    }
    return arcx_coord_state_precondition_err(
        (arcx_coord_state)ARCX_COORD_GET_STATE(expected)
    );
}

arcx_coord_lock_status arcx_coord_mutex_lock_or_poison(
    struct arcx_backend_coordinator *c,
    arcx_plat_mutex *m,
    const arcx_coord_commit_permit *held_permit,
    const arcx_context *opt_ctx,
    uint64_t ctx_start_ns,
    uint32_t max_wait_ms
) {
    uint64_t ctx_max_elapsed_ms = 0u;
    uint64_t local_start_ns = 0u;
    uint32_t yield_iters = 0u;
#if defined(ARCX_INTERNAL_TESTS)
    int is_cache = 0;
#endif

    if (c == NULL || m == NULL || held_permit == NULL) {
        return ARCX_COORD_LOCK_ERR_INVALID_ARG;
    }
    if (m != &c->cache_mutex && m != &c->zip_gate_mutex) {
        return ARCX_COORD_LOCK_ERR_INVALID_ARG;
    }
    if (arcx_coord_permit_validate(c, held_permit) != ARCX_COORD_CTRL_OK) {
        return ARCX_COORD_LOCK_ERR_INVALID_ARG;
    }
    if (max_wait_ms > ARCX_PLAT_WAIT_MAX_MS) {
        return ARCX_COORD_LOCK_ERR_INVALID_ARG;
    }

#if defined(ARCX_INTERNAL_TESTS)
    is_cache = (m == &c->cache_mutex);
#endif

    /* T-CTX-10 precedence 1: cancellation strictly beats CTX-C1 / deadline / clock. */
    if (opt_ctx != NULL) {
        arcx_resource_limits limits;
        if (arcx_context_is_cancelled(opt_ctx) != 0) {
            return ARCX_COORD_LOCK_ERR_CANCELLED;
        }
        memset(&limits, 0, sizeof(limits));
        limits.struct_size = (uint32_t)sizeof(limits);
        limits.version = ARCX_API_DRAFT_VERSION;
        /* Documented contract: get_limits() failure maps to INVALID_ARG (no poison). */
        if (arcx_context_get_limits(opt_ctx, &limits, NULL) != ARCX_STATUS_OK) {
            return ARCX_COORD_LOCK_ERR_INVALID_ARG;
        }
        ctx_max_elapsed_ms = limits.max_elapsed_ms;
        /* CTX-C1 precedence 2: caller bug (NO latch_poison). */
        if (ctx_max_elapsed_ms > 0u && ctx_start_ns == 0u) {
            return ARCX_COORD_LOCK_ERR_CTX_START_MISSING;
        }
    }

    /* max_wait_ms == 0: single trylock attempt, skips monotonic clock completely. */
    if (max_wait_ms > 0u) {
        local_start_ns = arcx_coord_now_ns_internal();
        if (local_start_ns == 0u) {
            return ARCX_COORD_LOCK_ERR_CLOCK_FAIL;
        }
        if (opt_ctx != NULL && ctx_max_elapsed_ms > 0u) {
            uint64_t ctx_elapsed_ms = 0u;
            if (local_start_ns < ctx_start_ns) {
                return ARCX_COORD_LOCK_ERR_CLOCK_FAIL;
            }
            ctx_elapsed_ms = (local_start_ns - ctx_start_ns) / UINT64_C(1000000);
            if (ctx_elapsed_ms >= ctx_max_elapsed_ms) {
                return ARCX_COORD_LOCK_ERR_DEADLINE;
            }
        }
    }

    for (uint32_t iter = 0u; ; ++iter) {
        arcx_coord_lock_status elig = ARCX_COORD_LOCK_OK;
        arcx_plat_trylock_result tr = ARCX_PLAT_TRYLOCK_ERROR;

        if (opt_ctx != NULL && arcx_context_is_cancelled(opt_ctx) != 0) {
            return ARCX_COORD_LOCK_ERR_CANCELLED;
        }

        elig = arcx_coord_check_lock_elig(c, held_permit);
        if (elig != ARCX_COORD_LOCK_OK) {
            return elig;
        }

        if (max_wait_ms > 0u && iter > 0u) {
            uint64_t now_ns = arcx_coord_now_ns_internal();
            uint64_t local_elapsed_ms = 0u;
            if (now_ns == 0u || now_ns < local_start_ns) {
                return ARCX_COORD_LOCK_ERR_CLOCK_FAIL;
            }
            if (opt_ctx != NULL && ctx_max_elapsed_ms > 0u) {
                uint64_t ctx_elapsed_ms = 0u;
                if (now_ns < ctx_start_ns) {
                    return ARCX_COORD_LOCK_ERR_CLOCK_FAIL;
                }
                ctx_elapsed_ms = (now_ns - ctx_start_ns) / UINT64_C(1000000);
                if (ctx_elapsed_ms >= ctx_max_elapsed_ms) {
                    return ARCX_COORD_LOCK_ERR_DEADLINE;
                }
            }
            local_elapsed_ms = (now_ns - local_start_ns) / UINT64_C(1000000);
            if (local_elapsed_ms >= (uint64_t)max_wait_ms) {
                return ARCX_COORD_LOCK_ERR_BUSY_TIMEOUT;
            }
        }

#if defined(ARCX_INTERNAL_TESTS)
        arcx_coord_fire_pause_internal(ARCX_COORD_PAUSE_BEFORE_TRYLOCK, c);
        arcx_coord_test_cnt_inc_internal(
            is_cache ? &c->test_cnt.cache_lock_attempts
                     : &c->test_cnt.zip_lock_attempts
        );
#endif

        tr = arcx_plat_mutex_trylock(m);
        if (tr == ARCX_PLAT_TRYLOCK_ACQUIRED) {
            /* Immediate post-trylock eligibility re-check before returning OK. */
            elig = arcx_coord_check_lock_elig(c, held_permit);
            if (elig != ARCX_COORD_LOCK_OK) {
                if (arcx_plat_mutex_unlock(m) != 0) {
                    /* Do NOT retry unlock; poison and report TRYLOCK_FAIL. */
                    (void)arcx_coord_latch_poison(c);
                    return ARCX_COORD_LOCK_ERR_TRYLOCK_FAIL;
                }
#if defined(ARCX_INTERNAL_TESTS)
                arcx_coord_test_cnt_inc_internal(
                    is_cache ? &c->test_cnt.cache_unlock_count
                             : &c->test_cnt.zip_unlock_count
                );
#endif
                return elig;
            }
            return ARCX_COORD_LOCK_OK;
        }
        if (tr == ARCX_PLAT_TRYLOCK_ERROR) {
            (void)arcx_coord_latch_poison(c);
            return ARCX_COORD_LOCK_ERR_TRYLOCK_FAIL;
        }

        /* ARCX_PLAT_TRYLOCK_BUSY */
        if (max_wait_ms == 0u) {
            return ARCX_COORD_LOCK_ERR_BUSY_TIMEOUT;
        }
        if (yield_iters < 4u) {
            arcx_plat_thread_yield();
            yield_iters++;
        } else {
            if (arcx_plat_wait_slice_ms(1u) != 0) {
                /* Return SLEEP_FAIL WITHOUT calling latch_poison(c). */
                return ARCX_COORD_LOCK_ERR_SLEEP_FAIL;
            }
        }
    }
}

/* --------------------------------------------------------------------------
 * Layer 1 Test Hooks & Observable Getters — coord_internal.h §11
 * -------------------------------------------------------------------------- */

#if defined(ARCX_INTERNAL_TESTS)

void arcx_coord_set_pause_hook_for_test(
    arcx_coord_pause_fn fn,
    void *user_data
) {
    g_coord_pause_hook = fn;
    g_coord_pause_user_data = user_data;
}

void arcx_coord_set_destroy_order_hook_for_test(
    arcx_coord_destroy_order order
) {
    g_coord_destroy_order = (order == ARCX_COORD_DESTROY_ORDER_ZIP_FIRST)
        ? ARCX_COORD_DESTROY_ORDER_ZIP_FIRST
        : ARCX_COORD_DESTROY_ORDER_CACHE_FIRST;
}

void arcx_coord_set_mutex_fault_hook_for_test(
    arcx_coord_mutex_fault_fn fn,
    void *user_data
) {
    size_t r;
    size_t p;
    g_coord_mutex_fault_hook = fn;
    g_coord_mutex_fault_user_data = user_data;
    for (r = 0u; r < 3u; ++r) {
        for (p = 0u; p < 3u; ++p) {
            arcx_coord_u32_store_cas_seq(&g_coord_fault_ordinals[r][p], 0u);
        }
    }
}

void arcx_coord_set_thread_clock_hook_for_test(
    arcx_coord_thread_clock_fn fn,
    void *user_data
) {
    g_coord_thread_clock_hook = fn;
    g_coord_thread_clock_user_data = user_data;
}

void arcx_coord_seed_state_for_test(
    struct arcx_backend_coordinator *c,
    const arcx_coord_seed_state *seed
) {
    if (c == NULL || seed == NULL) {
        return;
    }
    if (seed->set_ctrl != 0u &&
        (uint32_t)seed->state <= (uint32_t)ARCX_COORD_FINALIZING &&
        seed->active_commits <= ARCX_COORD_ACTIVE_COMMITS_MAX) {
        arcx_coord_u32_store_cas_seq(
            &c->coord_ctrl,
            ARCX_COORD_PACK(seed->state, seed->active_commits)
        );
    }
    if (seed->set_seqs != 0u) {
        arcx_coord_u32_store_cas_seq(&c->sf_budget_seq, seed->sf_budget_seq);
        arcx_coord_u32_store_cas_seq(&c->zip_gate_seq, seed->zip_gate_seq);
        arcx_coord_u32_store_cas_seq(&c->drain_seq, seed->drain_seq);
    }
    if (seed->set_cache_domain != 0u) {
        c->probe_epoch = seed->probe_epoch;
        c->active_probe_budget_bytes = seed->active_probe_budget_bytes;
        c->in_flight_count = seed->in_flight_count;
        if (c->in_flight_slots != NULL &&
            seed->seed_slot_count > 0u &&
            seed->seed_slots != NULL &&
            seed->seed_slot_count <= c->in_flight_cap) {
            memcpy(
                c->in_flight_slots,
                seed->seed_slots,
                (size_t)seed->seed_slot_count * sizeof(*c->in_flight_slots)
            );
            if (seed->seed_slot_count < c->in_flight_cap) {
                memset(
                    c->in_flight_slots + seed->seed_slot_count,
                    0,
                    (size_t)(c->in_flight_cap - seed->seed_slot_count) *
                        sizeof(*c->in_flight_slots)
                );
            }
        }
    }
    if (seed->set_zip_domain != 0u) {
        c->zip_gate_busy = seed->zip_gate_busy;
        c->zip_gate_waiters = seed->zip_gate_waiters;
    }
    if (seed->set_mutex_flags != 0u) {
        c->cache_mutex.initialized = seed->cache_initialized;
        c->zip_gate_mutex.initialized = seed->zip_initialized;
        c->cache_life = seed->cache_life;
        c->zip_gate_life = seed->zip_gate_life;
    }
    if (seed->set_quarantine_reason != 0u) {
        arcx_coord_u32_store_cas_seq(
            &c->quarantine_reason,
            (uint32_t)seed->quarantine_reason
        );
    }
    if (seed->set_destroy_diags != 0u) {
        c->rc_cache_destroy = seed->rc_cache_destroy;
        c->rc_zip_destroy = seed->rc_zip_destroy;
    }
    if (seed->set_reset_diag != 0u) {
        c->reset_diag = seed->reset_diag;
    }
}

arcx_coord_state arcx_coord_get_state_for_test(
    struct arcx_backend_coordinator *c
) {
    if (c == NULL) {
        return ARCX_COORD_UNINIT;
    }
    return (arcx_coord_state)ARCX_COORD_GET_STATE(
        arcx_plat_atomic_u32_load_seq(&c->coord_ctrl)
    );
}

uint32_t arcx_coord_get_commits_for_test(
    struct arcx_backend_coordinator *c
) {
    if (c == NULL) {
        return 0u;
    }
    return ARCX_COORD_GET_COMMITS(
        arcx_plat_atomic_u32_load_seq(&c->coord_ctrl)
    );
}

void arcx_coord_get_seq_values_for_test(
    struct arcx_backend_coordinator *c,
    uint32_t *out_sf_budget,
    uint32_t *out_zip_gate,
    uint32_t *out_drain
) {
    if (c == NULL) {
        return;
    }
    if (out_sf_budget != NULL) {
        *out_sf_budget = arcx_plat_atomic_u32_load_seq(&c->sf_budget_seq);
    }
    if (out_zip_gate != NULL) {
        *out_zip_gate = arcx_plat_atomic_u32_load_seq(&c->zip_gate_seq);
    }
    if (out_drain != NULL) {
        *out_drain = arcx_plat_atomic_u32_load_seq(&c->drain_seq);
    }
}

arcx_coord_quarantine_reason arcx_coord_get_quarantine_reason_for_test(
    struct arcx_backend_coordinator *c
) {
    return arcx_coord_get_quarantine_reason(c);
}

void arcx_coord_get_mutex_status_for_test(
    const struct arcx_backend_coordinator *c,
    uint8_t *out_cache_init,
    arcx_mutex_life *out_cache_life,
    uint8_t *out_zip_init,
    arcx_mutex_life *out_zip_life
) {
    if (c == NULL) {
        return;
    }
    if (out_cache_init != NULL) {
        *out_cache_init = c->cache_mutex.initialized;
    }
    if (out_cache_life != NULL) {
        *out_cache_life = c->cache_life;
    }
    if (out_zip_init != NULL) {
        *out_zip_init = c->zip_gate_mutex.initialized;
    }
    if (out_zip_life != NULL) {
        *out_zip_life = c->zip_gate_life;
    }
}

uint32_t arcx_coord_get_zip_gate_waiters_for_test(
    const struct arcx_backend_coordinator *c
) {
    if (c == NULL) {
        return 0u;
    }
    return c->zip_gate_waiters;
}

void arcx_coord_get_destroy_diags_for_test(
    const struct arcx_backend_coordinator *c,
    arcx_coord_destroy_diag *out_cache,
    arcx_coord_destroy_diag *out_zip
) {
    if (c == NULL) {
        return;
    }
    if (out_cache != NULL) {
        *out_cache = c->rc_cache_destroy;
    }
    if (out_zip != NULL) {
        *out_zip = c->rc_zip_destroy;
    }
}

void arcx_coord_get_reset_diag_for_test(
    const struct arcx_backend_coordinator *c,
    arcx_coord_reset_diag *out_diag
) {
    if (c == NULL || out_diag == NULL) {
        return;
    }
    *out_diag = c->reset_diag;
}

void arcx_coord_reset_test_counters_for_test(
    struct arcx_backend_coordinator *c
) {
    if (c == NULL) {
        return;
    }
    arcx_coord_u32_store_cas_seq(&c->test_cnt.cache_init_count, 0u);
    arcx_coord_u32_store_cas_seq(&c->test_cnt.zip_init_count, 0u);
    arcx_coord_u32_store_cas_seq(&c->test_cnt.cache_destroy_count, 0u);
    arcx_coord_u32_store_cas_seq(&c->test_cnt.zip_destroy_count, 0u);
    arcx_coord_u32_store_cas_seq(&c->test_cnt.rollback_destroy_count, 0u);
    arcx_coord_u32_store_cas_seq(&c->test_cnt.attr_init_count, 0u);
    arcx_coord_u32_store_cas_seq(&c->test_cnt.attr_destroy_count, 0u);
    arcx_coord_u32_store_cas_seq(&c->test_cnt.cache_lock_attempts, 0u);
    arcx_coord_u32_store_cas_seq(&c->test_cnt.zip_lock_attempts, 0u);
    arcx_coord_u32_store_cas_seq(&c->test_cnt.cache_unlock_count, 0u);
    arcx_coord_u32_store_cas_seq(&c->test_cnt.zip_unlock_count, 0u);
    arcx_coord_u32_store_cas_seq(&c->test_cnt.shared_write_count, 0u);
    arcx_coord_u32_store_cas_seq(&c->test_cnt.sf_budget_seq_inc_count, 0u);
    arcx_coord_u32_store_cas_seq(&c->test_cnt.zip_gate_seq_inc_count, 0u);
    arcx_coord_u32_store_cas_seq(&c->test_cnt.drain_seq_inc_count, 0u);
    arcx_coord_u32_store_cas_seq(&c->test_cnt.try_quarantine_count, 0u);
    arcx_coord_u32_store_cas_seq(&c->test_cnt.last_try_quarantine_rc_bits, 0u);
    arcx_coord_u32_store_cas_seq(&c->test_cnt.last_latch_poison_rc_bits, 0u);
    arcx_coord_u32_store_cas_seq(&c->test_cnt.post_destroy_op_count, 0u);
    arcx_coord_u32_store_cas_seq(&c->test_cnt.reset_count, 0u);
    arcx_coord_u32_store_cas_seq(&c->test_cnt.free_count, 0u);
    arcx_coord_u32_store_cas_seq(&c->test_cnt.waiter_begin_commit_ok, 0u);
    arcx_coord_u32_store_cas_seq(&c->test_cnt.waiter_end_commit_calls, 0u);
    arcx_coord_u32_store_cas_seq(&c->test_cnt.waiter_lock_attempts, 0u);
    arcx_coord_u32_store_cas_seq(&c->test_cnt.waiter_shared_writes, 0u);
}

void arcx_coord_reset_waiter_deltas_for_test(
    struct arcx_backend_coordinator *c
) {
    if (c == NULL) {
        return;
    }
    arcx_coord_u32_store_cas_seq(&c->test_cnt.waiter_begin_commit_ok, 0u);
    arcx_coord_u32_store_cas_seq(&c->test_cnt.waiter_end_commit_calls, 0u);
    arcx_coord_u32_store_cas_seq(&c->test_cnt.waiter_lock_attempts, 0u);
    arcx_coord_u32_store_cas_seq(&c->test_cnt.waiter_shared_writes, 0u);
}

void arcx_coord_get_test_counters_for_test(
    struct arcx_backend_coordinator *c,
    arcx_coord_test_counters *out
) {
    if (c == NULL || out == NULL) {
        return;
    }
    memset(out, 0, sizeof(*out));
    out->cache_init_count = arcx_plat_atomic_u32_load_seq(&c->test_cnt.cache_init_count);
    out->zip_init_count = arcx_plat_atomic_u32_load_seq(&c->test_cnt.zip_init_count);
    out->cache_destroy_count = arcx_plat_atomic_u32_load_seq(&c->test_cnt.cache_destroy_count);
    out->zip_destroy_count = arcx_plat_atomic_u32_load_seq(&c->test_cnt.zip_destroy_count);
    out->rollback_destroy_count = arcx_plat_atomic_u32_load_seq(&c->test_cnt.rollback_destroy_count);
    out->attr_init_count = arcx_plat_atomic_u32_load_seq(&c->test_cnt.attr_init_count);
    out->attr_destroy_count = arcx_plat_atomic_u32_load_seq(&c->test_cnt.attr_destroy_count);
    out->cache_lock_attempts = arcx_plat_atomic_u32_load_seq(&c->test_cnt.cache_lock_attempts);
    out->zip_lock_attempts = arcx_plat_atomic_u32_load_seq(&c->test_cnt.zip_lock_attempts);
    out->cache_unlock_count = arcx_plat_atomic_u32_load_seq(&c->test_cnt.cache_unlock_count);
    out->zip_unlock_count = arcx_plat_atomic_u32_load_seq(&c->test_cnt.zip_unlock_count);
    out->shared_write_count = arcx_plat_atomic_u32_load_seq(&c->test_cnt.shared_write_count);
    out->sf_budget_seq_inc_count = arcx_plat_atomic_u32_load_seq(&c->test_cnt.sf_budget_seq_inc_count);
    out->zip_gate_seq_inc_count = arcx_plat_atomic_u32_load_seq(&c->test_cnt.zip_gate_seq_inc_count);
    out->drain_seq_inc_count = arcx_plat_atomic_u32_load_seq(&c->test_cnt.drain_seq_inc_count);
    out->try_quarantine_count = arcx_plat_atomic_u32_load_seq(&c->test_cnt.try_quarantine_count);
    out->last_try_quarantine_rc = arcx_coord_bits_to_i32(
        arcx_plat_atomic_u32_load_seq(&c->test_cnt.last_try_quarantine_rc_bits)
    );
    out->last_latch_poison_rc = arcx_coord_bits_to_i32(
        arcx_plat_atomic_u32_load_seq(&c->test_cnt.last_latch_poison_rc_bits)
    );
    out->post_destroy_op_count = arcx_plat_atomic_u32_load_seq(&c->test_cnt.post_destroy_op_count);
    out->reset_count = arcx_plat_atomic_u32_load_seq(&c->test_cnt.reset_count);
    out->free_count = arcx_plat_atomic_u32_load_seq(&c->test_cnt.free_count);
    out->waiter_begin_commit_ok = arcx_plat_atomic_u32_load_seq(&c->test_cnt.waiter_begin_commit_ok);
    out->waiter_end_commit_calls = arcx_plat_atomic_u32_load_seq(&c->test_cnt.waiter_end_commit_calls);
    out->waiter_lock_attempts = arcx_plat_atomic_u32_load_seq(&c->test_cnt.waiter_lock_attempts);
    out->waiter_shared_writes = arcx_plat_atomic_u32_load_seq(&c->test_cnt.waiter_shared_writes);
}

#endif /* ARCX_INTERNAL_TESTS */
