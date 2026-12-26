#include "coord/coord_internal.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

extern uint64_t arcx_coord_now_ns_internal(void);
#if defined(ARCX_INTERNAL_TESTS)
extern void arcx_coord_fire_pause_internal(
    arcx_coord_pause_point point,
    struct arcx_backend_coordinator *c
);
extern void arcx_coord_test_cnt_inc_internal(arcx_plat_atomic_u32 *field);
#endif

#define ARCX_COORD_NS_PER_MS UINT64_C(1000000)

typedef enum coord_ctx_check_rc {
    COORD_CTX_OK            = 0,
    COORD_CTX_CANCELLED     = 1,
    COORD_CTX_DEADLINE      = 2,
    COORD_CTX_START_MISSING = 3, /* CTX-C1 caller bug (no poison) */
    COORD_CTX_LIMITS_FAIL   = 4, /* get_limits failure (no poison pre-registration) */
    COORD_CTX_CLOCK_FAIL    = 5  /* Real OS clock fault (latch_poison) */
} coord_ctx_check_rc;

#if defined(ARCX_INTERNAL_TESTS)
static void coord_pause(
    arcx_coord_pause_point point,
    struct arcx_backend_coordinator *c
) {
    arcx_coord_fire_pause_internal(point, c);
}

static void coord_cnt_inc(arcx_plat_atomic_u32 *field) {
    arcx_coord_test_cnt_inc_internal(field);
}
#endif

static arcx_coord_ctrl_status coord_waiter_end_commit(
    struct arcx_backend_coordinator *c,
    arcx_coord_commit_permit *p
) {
#if defined(ARCX_INTERNAL_TESTS)
    coord_cnt_inc(&c->test_cnt.waiter_end_commit_calls);
#endif
    return arcx_coord_end_commit(c, p, NULL);
}

/*
 * Checks cooperative cancellation and optional monotonic deadline.
 * Precedence (T-CTX-10 / V1E-H-02 / V11-L-06):
 *   1. arcx_context_is_cancelled(opt_ctx)
 *   2. arcx_context_get_limits()
 *   3. CTX-C1 (max_elapsed_ms > 0 && ctx_start_ns == 0 -> distinct no-poison rc)
 *   4. arcx_coord_now_ns_internal() (honors TLS thread_clock_hook in tests)
 */
static coord_ctx_check_rc coord_check_ctx_deadline(
    const arcx_context *opt_ctx,
    uint64_t ctx_start_ns
) {
    arcx_resource_limits limits;
    uint64_t now_ns;
    uint64_t elapsed_ms;

    if (opt_ctx == NULL) {
        return COORD_CTX_OK;
    }
    if (arcx_context_is_cancelled(opt_ctx) != 0) {
        return COORD_CTX_CANCELLED;
    }

    memset(&limits, 0, sizeof(limits));
    limits.struct_size = (uint32_t)sizeof(limits);
    limits.version = ARCX_API_DRAFT_VERSION;
    if (arcx_context_get_limits(opt_ctx, &limits, NULL) != ARCX_STATUS_OK) {
        return COORD_CTX_LIMITS_FAIL;
    }

    if (limits.max_elapsed_ms == 0u) {
        return COORD_CTX_OK;
    }
    if (ctx_start_ns == 0u) {
        return COORD_CTX_START_MISSING;
    }

    now_ns = arcx_coord_now_ns_internal();
    if (now_ns == 0u || now_ns < ctx_start_ns) {
        return COORD_CTX_CLOCK_FAIL;
    }

    elapsed_ms = (now_ns - ctx_start_ns) / ARCX_COORD_NS_PER_MS;
    if (elapsed_ms >= limits.max_elapsed_ms) {
        return COORD_CTX_DEADLINE;
    }

    return COORD_CTX_OK;
}

static arcx_coord_status coord_map_ctx_rc(coord_ctx_check_rc crc) {
    switch (crc) {
    case COORD_CTX_CANCELLED:
        return ARCX_COORD_STATUS_CANCELLED;
    case COORD_CTX_DEADLINE:
        return ARCX_COORD_STATUS_RESOURCE_LIMIT;
    case COORD_CTX_START_MISSING:
    case COORD_CTX_LIMITS_FAIL:
    case COORD_CTX_CLOCK_FAIL:
        return ARCX_COORD_STATUS_INTERNAL;
    case COORD_CTX_OK:
    default:
        return ARCX_COORD_STATUS_OK;
    }
}

static arcx_coord_status coord_map_lock_rc_no_reg(arcx_coord_lock_status lrc) {
    switch (lrc) {
    case ARCX_COORD_LOCK_ERR_CANCELLED:
        return ARCX_COORD_STATUS_CANCELLED;
    case ARCX_COORD_LOCK_ERR_DEADLINE:
    case ARCX_COORD_LOCK_ERR_BUSY_TIMEOUT:
        return ARCX_COORD_STATUS_RESOURCE_LIMIT;
    case ARCX_COORD_LOCK_ERR_INVALID_ARG:
    case ARCX_COORD_LOCK_ERR_POISONED:
    case ARCX_COORD_LOCK_ERR_QUARANTINED:
    case ARCX_COORD_LOCK_ERR_NOT_ACTIVE:
    case ARCX_COORD_LOCK_ERR_TRYLOCK_FAIL:
    case ARCX_COORD_LOCK_ERR_SLEEP_FAIL:
    case ARCX_COORD_LOCK_ERR_CLOCK_FAIL:
    case ARCX_COORD_LOCK_ERR_CTX_START_MISSING:
    case ARCX_COORD_LOCK_OK:
    default:
        return ARCX_COORD_STATUS_INTERNAL;
    }
}

/*
 * Computes remaining local wait budget in milliseconds without underflow.
 * Returns 1 while remaining budget is available (or cap_ms == 0u).
 * Returns 0 on real clock fault (*out_clock_fault = 1) or exhaustion (*out_clock_fault = 0).
 */
static int coord_calc_local_rem_ms(
    uint32_t cap_ms,
    uint64_t local_start_ns,
    uint32_t *out_rem_ms,
    int *out_clock_fault
) {
    uint64_t now_ns;
    uint64_t elapsed_ms;

    *out_clock_fault = 0;
    if (cap_ms == 0u) {
        *out_rem_ms = 0u;
        return 1;
    }

    now_ns = arcx_coord_now_ns_internal();
    if (now_ns == 0u || now_ns < local_start_ns) {
        *out_rem_ms = 0u;
        *out_clock_fault = 1;
        return 0;
    }

    elapsed_ms = (now_ns - local_start_ns) / ARCX_COORD_NS_PER_MS;
    if (elapsed_ms >= (uint64_t)cap_ms) {
        *out_rem_ms = 0u;
        return 0;
    }

    *out_rem_ms = cap_ms - (uint32_t)elapsed_ms;
    return 1;
}

arcx_coord_status arcx_coord_zip_gate_acquire(
    struct arcx_backend_coordinator *c,
    const arcx_context *opt_ctx,
    uint64_t start_ns,
    uint32_t lock_max_wait_ms
) {
    arcx_coord_commit_permit p = ARCX_COORD_COMMIT_PERMIT_INIT;
    arcx_coord_status exit_rc = ARCX_COORD_STATUS_OK;
    arcx_coord_ctrl_status brc;
    arcx_coord_lock_status lrc;
    coord_ctx_check_rc crc;
    uint64_t local_start_ns = 0u;
    uint32_t cap_ms;
    uint32_t rem_ms;
    int clock_fault = 0;
    int registered = 0;
    int just_registered = 0;
    int became_zero = 0;

    if (c == NULL || lock_max_wait_ms > ARCX_PLAT_WAIT_MAX_MS) {
        return ARCX_COORD_STATUS_INVALID_ARG;
    }

    crc = coord_check_ctx_deadline(opt_ctx, start_ns);
    if (crc != COORD_CTX_OK) {
        if (crc == COORD_CTX_CLOCK_FAIL) {
            (void)arcx_coord_latch_poison(c);
        }
        return coord_map_ctx_rc(crc);
    }

    /* V11-M-01: cap local wait independently of caller's ctx_start_ns deadline. */
    cap_ms = (lock_max_wait_ms < ARCX_COORD_LOCK_MAX_WAIT_MS)
                 ? lock_max_wait_ms
                 : ARCX_COORD_LOCK_MAX_WAIT_MS;
    if (lock_max_wait_ms > 0u) {
        local_start_ns = arcx_coord_now_ns_internal();
        if (local_start_ns == 0u) {
            (void)arcx_coord_latch_poison(c);
            return ARCX_COORD_STATUS_INTERNAL;
        }
    }

    brc = arcx_coord_begin_commit(c, 0, &p);
    if (brc != ARCX_COORD_CTRL_OK) {
        return ARCX_COORD_STATUS_INTERNAL;
    }
#if defined(ARCX_INTERNAL_TESTS)
    coord_cnt_inc(&c->test_cnt.waiter_begin_commit_ok);
#endif

    rem_ms = cap_ms;
    if (cap_ms > 0u) {
        /* E-M-03 / IR-L-01: preserve T-CTX-10 cancel precedence before registration. */
        if (opt_ctx != NULL && arcx_context_is_cancelled(opt_ctx) != 0) {
            if (coord_waiter_end_commit(c, &p) != ARCX_COORD_CTRL_OK) {
                return ARCX_COORD_STATUS_INTERNAL;
            }
            return ARCX_COORD_STATUS_CANCELLED;
        }

        if (!coord_calc_local_rem_ms(cap_ms, local_start_ns, &rem_ms, &clock_fault)) {
            if (clock_fault != 0) {
                (void)arcx_coord_latch_poison(c);
                /* IR-L-02: already poisoned and returning INTERNAL. */
                (void)coord_waiter_end_commit(c, &p);
                return ARCX_COORD_STATUS_INTERNAL;
            }
            if (coord_waiter_end_commit(c, &p) != ARCX_COORD_CTRL_OK) {
                return ARCX_COORD_STATUS_INTERNAL;
            }
            return ARCX_COORD_STATUS_RESOURCE_LIMIT;
        }
    }

#if defined(ARCX_INTERNAL_TESTS)
    coord_cnt_inc(&c->test_cnt.waiter_lock_attempts);
#endif
    lrc = arcx_coord_mutex_lock_or_poison(
        c,
        &c->zip_gate_mutex,
        &p,
        opt_ctx,
        start_ns,
        rem_ms
    );
    if (lrc != ARCX_COORD_LOCK_OK) {
        if (lrc == ARCX_COORD_LOCK_ERR_SLEEP_FAIL ||
            lrc == ARCX_COORD_LOCK_ERR_CLOCK_FAIL) {
            (void)arcx_coord_latch_poison(c);
        }
        coord_waiter_end_commit(c, &p);
        return coord_map_lock_rc_no_reg(lrc);
    }

    while (c->zip_gate_busy != 0u) {
        uint32_t seen;
        uint32_t sleep_ms;

        if (cap_ms == 0u) {
            if (arcx_plat_mutex_unlock(&c->zip_gate_mutex) != 0) {
                (void)arcx_coord_latch_poison(c);
                coord_waiter_end_commit(c, &p);
                return ARCX_COORD_STATUS_INTERNAL;
            }
#if defined(ARCX_INTERNAL_TESTS)
            coord_cnt_inc(&c->test_cnt.zip_unlock_count);
#endif
            coord_waiter_end_commit(c, &p);
            return ARCX_COORD_STATUS_RESOURCE_LIMIT;
        }

        if (registered == 0) {
            if (c->zip_gate_waiters == UINT32_MAX) {
                if (arcx_plat_mutex_unlock(&c->zip_gate_mutex) != 0) {
                    (void)arcx_coord_latch_poison(c);
                    /* IR-L-02: already poisoned and returning INTERNAL. */
                    (void)coord_waiter_end_commit(c, &p);
                    return ARCX_COORD_STATUS_INTERNAL;
                }
#if defined(ARCX_INTERNAL_TESTS)
                coord_cnt_inc(&c->test_cnt.zip_unlock_count);
#endif
                if (coord_waiter_end_commit(c, &p) != ARCX_COORD_CTRL_OK) {
                    return ARCX_COORD_STATUS_INTERNAL;
                }
                return ARCX_COORD_STATUS_RESOURCE_LIMIT;
            }
#if defined(ARCX_INTERNAL_TESTS)
            coord_pause(ARCX_COORD_PAUSE_AFTER_LOCK_BEFORE_WRITE, c);
#endif
            c->zip_gate_waiters++;
            registered = 1;
            just_registered = 1;
#if defined(ARCX_INTERNAL_TESTS)
            coord_cnt_inc(&c->test_cnt.shared_write_count);
            coord_cnt_inc(&c->test_cnt.waiter_shared_writes);
#endif
        }

        seen = arcx_plat_atomic_u32_load_seq(&c->zip_gate_seq);
        if (arcx_plat_mutex_unlock(&c->zip_gate_mutex) != 0) {
            (void)arcx_coord_latch_poison(c);
            /* IR-L-02: already poisoned and returning INTERNAL. */
            (void)coord_waiter_end_commit(c, &p);
            return ARCX_COORD_STATUS_INTERNAL;
        }
#if defined(ARCX_INTERNAL_TESTS)
        coord_cnt_inc(&c->test_cnt.zip_unlock_count);
#endif
        if (coord_waiter_end_commit(c, &p) != ARCX_COORD_CTRL_OK) {
            return ARCX_COORD_STATUS_INTERNAL;
        }

        /* E-M-04: fire REGISTERED_BEFORE_FIRST_SLEEP with 0 locks & 0 permits held. */
        if (just_registered != 0) {
            just_registered = 0;
#if defined(ARCX_INTERNAL_TESTS)
            coord_pause(ARCX_COORD_PAUSE_REGISTERED_BEFORE_FIRST_SLEEP, c);
#endif
        }

        for (;;) {
#if defined(ARCX_INTERNAL_TESTS)
            coord_pause(ARCX_COORD_PAUSE_WAITER_SLEEPING_NO_PERMIT, c);
#endif
            crc = coord_check_ctx_deadline(opt_ctx, start_ns);
            if (crc != COORD_CTX_OK) {
                if (crc == COORD_CTX_CLOCK_FAIL) {
                    (void)arcx_coord_latch_poison(c);
                    return ARCX_COORD_STATUS_INTERNAL;
                }
                exit_rc = coord_map_ctx_rc(crc);
                goto cleanup_waiter;
            }

            if (!coord_calc_local_rem_ms(cap_ms, local_start_ns, &rem_ms, &clock_fault)) {
                if (clock_fault != 0) {
                    (void)arcx_coord_latch_poison(c);
                    return ARCX_COORD_STATUS_INTERNAL;
                }
                exit_rc = ARCX_COORD_STATUS_RESOURCE_LIMIT;
                goto cleanup_waiter;
            }

            sleep_ms = (rem_ms < ARCX_COORD_WAIT_SLICE_MAX_MS)
                           ? rem_ms
                           : ARCX_COORD_WAIT_SLICE_MAX_MS;
            if (arcx_plat_wait_slice_ms(sleep_ms) != 0) {
                (void)arcx_coord_latch_poison(c);
                return ARCX_COORD_STATUS_INTERNAL;
            }

#if defined(ARCX_INTERNAL_TESTS)
            coord_pause(ARCX_COORD_PAUSE_BEFORE_WAITER_REACQUIRE_COMMIT, c);
#endif
            brc = arcx_coord_begin_commit(c, 0, &p);
            if (brc == ARCX_COORD_CTRL_ERR_DRAINING) {
                exit_rc = ARCX_COORD_STATUS_INTERNAL;
                goto cleanup_waiter;
            }
            if (brc != ARCX_COORD_CTRL_OK) {
                return ARCX_COORD_STATUS_INTERNAL;
            }
#if defined(ARCX_INTERNAL_TESTS)
            coord_cnt_inc(&c->test_cnt.waiter_begin_commit_ok);
#endif

            if (arcx_plat_atomic_u32_load_seq(&c->zip_gate_seq) != seen) {
                break;
            }
            if (coord_waiter_end_commit(c, &p) != ARCX_COORD_CTRL_OK) {
                return ARCX_COORD_STATUS_INTERNAL;
            }
        }

        /* E-M-03: preserve T-CTX-10 cancel precedence immediately after wake. */
        if (opt_ctx != NULL && arcx_context_is_cancelled(opt_ctx) != 0) {
            if (coord_waiter_end_commit(c, &p) != ARCX_COORD_CTRL_OK) {
                return ARCX_COORD_STATUS_INTERNAL;
            }
            exit_rc = ARCX_COORD_STATUS_CANCELLED;
            goto cleanup_waiter;
        }

        if (!coord_calc_local_rem_ms(cap_ms, local_start_ns, &rem_ms, &clock_fault)) {
            if (clock_fault != 0) {
                (void)arcx_coord_latch_poison(c);
                /* IR-L-02: already poisoned and returning INTERNAL. */
                (void)coord_waiter_end_commit(c, &p);
                return ARCX_COORD_STATUS_INTERNAL;
            }
            if (coord_waiter_end_commit(c, &p) != ARCX_COORD_CTRL_OK) {
                return ARCX_COORD_STATUS_INTERNAL;
            }
            exit_rc = ARCX_COORD_STATUS_RESOURCE_LIMIT;
            goto cleanup_waiter;
        }

#if defined(ARCX_INTERNAL_TESTS)
        coord_cnt_inc(&c->test_cnt.waiter_lock_attempts);
#endif
        lrc = arcx_coord_mutex_lock_or_poison(
            c,
            &c->zip_gate_mutex,
            &p,
            opt_ctx,
            start_ns,
            rem_ms
        );
        if (lrc != ARCX_COORD_LOCK_OK) {
            if (lrc == ARCX_COORD_LOCK_ERR_SLEEP_FAIL ||
                lrc == ARCX_COORD_LOCK_ERR_CLOCK_FAIL) {
                (void)arcx_coord_latch_poison(c);
                /* IR-L-02: already poisoned and returning INTERNAL. */
                (void)coord_waiter_end_commit(c, &p);
                return ARCX_COORD_STATUS_INTERNAL;
            }
            if (coord_waiter_end_commit(c, &p) != ARCX_COORD_CTRL_OK) {
                return ARCX_COORD_STATUS_INTERNAL;
            }
            if (lrc == ARCX_COORD_LOCK_ERR_CANCELLED) {
                exit_rc = ARCX_COORD_STATUS_CANCELLED;
                goto cleanup_waiter;
            }
            if (lrc == ARCX_COORD_LOCK_ERR_DEADLINE ||
                lrc == ARCX_COORD_LOCK_ERR_BUSY_TIMEOUT) {
                exit_rc = ARCX_COORD_STATUS_RESOURCE_LIMIT;
                goto cleanup_waiter;
            }
            if (lrc == ARCX_COORD_LOCK_ERR_NOT_ACTIVE) {
                exit_rc = ARCX_COORD_STATUS_INTERNAL;
                goto cleanup_waiter;
            }
            return ARCX_COORD_STATUS_INTERNAL;
        }
    }

#if defined(ARCX_INTERNAL_TESTS)
    coord_pause(ARCX_COORD_PAUSE_AFTER_LOCK_BEFORE_WRITE, c);
#endif
    /* Runtime underflow guard (must survive Release/-DNDEBUG builds). */
    if (registered != 0 && c->zip_gate_waiters == 0u) {
        if (arcx_plat_mutex_unlock(&c->zip_gate_mutex) == 0) {
#if defined(ARCX_INTERNAL_TESTS)
            coord_cnt_inc(&c->test_cnt.zip_unlock_count);
#endif
        }
        (void)arcx_coord_latch_poison(c);
        /* IR-L-02: already poisoned and returning INTERNAL. */
        (void)coord_waiter_end_commit(c, &p);
        return ARCX_COORD_STATUS_INTERNAL;
    }

    if (registered != 0) {
        c->zip_gate_waiters--;
        registered = 0;
    }
    c->zip_gate_busy = 1u;
#if defined(ARCX_INTERNAL_TESTS)
    coord_cnt_inc(&c->test_cnt.shared_write_count);
    coord_cnt_inc(&c->test_cnt.waiter_shared_writes);
    coord_pause(ARCX_COORD_PAUSE_AFTER_SHARED_WRITE_BEFORE_UNLOCK, c);
#endif

    if (arcx_plat_mutex_unlock(&c->zip_gate_mutex) != 0) {
        (void)arcx_coord_latch_poison(c);
        /* IR-L-02: already poisoned and returning INTERNAL. */
        (void)coord_waiter_end_commit(c, &p);
        return ARCX_COORD_STATUS_INTERNAL;
    }
#if defined(ARCX_INTERNAL_TESTS)
    coord_cnt_inc(&c->test_cnt.zip_unlock_count);
    coord_pause(ARCX_COORD_PAUSE_BEFORE_END_COMMIT, c);
#endif
    if (coord_waiter_end_commit(c, &p) != ARCX_COORD_CTRL_OK) {
        return ARCX_COORD_STATUS_INTERNAL;
    }
    return ARCX_COORD_STATUS_OK;

cleanup_waiter:
#if defined(ARCX_INTERNAL_TESTS)
    coord_pause(ARCX_COORD_PAUSE_BEFORE_WAITER_CLEANUP_COMMIT, c);
#endif
    brc = arcx_coord_begin_commit(c, 1, &p);
    if (brc != ARCX_COORD_CTRL_OK) {
        return ARCX_COORD_STATUS_INTERNAL;
    }
#if defined(ARCX_INTERNAL_TESTS)
    coord_cnt_inc(&c->test_cnt.waiter_begin_commit_ok);
    coord_cnt_inc(&c->test_cnt.waiter_lock_attempts);
#endif
    lrc = arcx_coord_mutex_lock_or_poison(
        c,
        &c->zip_gate_mutex,
        &p,
        NULL,
        0u,
        ARCX_COORD_LOCK_MAX_WAIT_MS
    );
    if (lrc != ARCX_COORD_LOCK_OK) {
        if (lrc == ARCX_COORD_LOCK_ERR_SLEEP_FAIL ||
            lrc == ARCX_COORD_LOCK_ERR_CLOCK_FAIL) {
            (void)arcx_coord_latch_poison(c);
        }
        coord_waiter_end_commit(c, &p);
        return ARCX_COORD_STATUS_INTERNAL;
    }

    /* Runtime underflow guard (must survive Release/-DNDEBUG builds). */
    if (registered != 0 && c->zip_gate_waiters == 0u) {
        if (arcx_plat_mutex_unlock(&c->zip_gate_mutex) == 0) {
#if defined(ARCX_INTERNAL_TESTS)
            coord_cnt_inc(&c->test_cnt.zip_unlock_count);
#endif
        }
        (void)arcx_coord_latch_poison(c);
        coord_waiter_end_commit(c, &p);
        return ARCX_COORD_STATUS_INTERNAL;
    }

    became_zero = 0;
    if (registered != 0) {
        c->zip_gate_waiters--;
        became_zero = (c->zip_gate_waiters == 0u) ? 1 : 0;
        registered = 0;
#if defined(ARCX_INTERNAL_TESTS)
        coord_cnt_inc(&c->test_cnt.shared_write_count);
        coord_cnt_inc(&c->test_cnt.waiter_shared_writes);
        coord_pause(ARCX_COORD_PAUSE_AFTER_SHARED_WRITE_BEFORE_UNLOCK, c);
#endif
    }

    if (arcx_plat_mutex_unlock(&c->zip_gate_mutex) != 0) {
        (void)arcx_coord_latch_poison(c);
        coord_waiter_end_commit(c, &p);
        return ARCX_COORD_STATUS_INTERNAL;
    }
#if defined(ARCX_INTERNAL_TESTS)
    coord_cnt_inc(&c->test_cnt.zip_unlock_count);
#endif
    if (became_zero != 0) {
#if defined(ARCX_INTERNAL_TESTS)
        coord_pause(ARCX_COORD_PAUSE_AFTER_UNLOCK_BEFORE_INC_SEQ, c);
#endif
        (void)arcx_plat_atomic_u32_inc_seq(&c->drain_seq);
#if defined(ARCX_INTERNAL_TESTS)
        coord_cnt_inc(&c->test_cnt.drain_seq_inc_count);
        coord_pause(ARCX_COORD_PAUSE_AFTER_INC_SEQ_BEFORE_END_COMMIT, c);
#endif
    }
    if (coord_waiter_end_commit(c, &p) != ARCX_COORD_CTRL_OK) {
        return ARCX_COORD_STATUS_INTERNAL;
    }
    return exit_rc;
}

arcx_coord_status arcx_coord_zip_gate_release(
    struct arcx_backend_coordinator *c
) {
    arcx_coord_commit_permit p = ARCX_COORD_COMMIT_PERMIT_INIT;
    arcx_coord_lock_status lrc;
    int waiters_zero;

    if (c == NULL) {
        return ARCX_COORD_STATUS_INVALID_ARG;
    }

    if (arcx_coord_begin_commit(c, 1, &p) != ARCX_COORD_CTRL_OK) {
        return ARCX_COORD_STATUS_INTERNAL;
    }

    lrc = arcx_coord_mutex_lock_or_poison(
        c,
        &c->zip_gate_mutex,
        &p,
        NULL,
        0u,
        ARCX_COORD_LOCK_MAX_WAIT_MS
    );
    if (lrc != ARCX_COORD_LOCK_OK) {
        if (lrc == ARCX_COORD_LOCK_ERR_SLEEP_FAIL ||
            lrc == ARCX_COORD_LOCK_ERR_CLOCK_FAIL) {
            (void)arcx_coord_latch_poison(c);
        }
        (void)arcx_coord_end_commit(c, &p, NULL);
        return ARCX_COORD_STATUS_INTERNAL;
    }

    /* V1E-M-08 corruption guard: only busy == 1u may be released. */
    if (c->zip_gate_busy != 1u) {
        if (arcx_plat_mutex_unlock(&c->zip_gate_mutex) == 0) {
#if defined(ARCX_INTERNAL_TESTS)
            coord_cnt_inc(&c->test_cnt.zip_unlock_count);
#endif
        }
        (void)arcx_coord_latch_poison(c);
        (void)arcx_coord_end_commit(c, &p, NULL);
        return ARCX_COORD_STATUS_INTERNAL;
    }

#if defined(ARCX_INTERNAL_TESTS)
    coord_pause(ARCX_COORD_PAUSE_AFTER_LOCK_BEFORE_WRITE, c);
#endif
    c->zip_gate_busy = 0u;
    waiters_zero = (c->zip_gate_waiters == 0u) ? 1 : 0;
#if defined(ARCX_INTERNAL_TESTS)
    coord_cnt_inc(&c->test_cnt.shared_write_count);
    coord_pause(ARCX_COORD_PAUSE_AFTER_SHARED_WRITE_BEFORE_UNLOCK, c);
#endif

    if (arcx_plat_mutex_unlock(&c->zip_gate_mutex) != 0) {
        (void)arcx_coord_latch_poison(c);
        (void)arcx_coord_end_commit(c, &p, NULL);
        return ARCX_COORD_STATUS_INTERNAL;
    }
#if defined(ARCX_INTERNAL_TESTS)
    coord_cnt_inc(&c->test_cnt.zip_unlock_count);
    coord_pause(ARCX_COORD_PAUSE_AFTER_UNLOCK_BEFORE_INC_SEQ, c);
#endif
    (void)arcx_plat_atomic_u32_inc_seq(&c->zip_gate_seq);
#if defined(ARCX_INTERNAL_TESTS)
    coord_cnt_inc(&c->test_cnt.zip_gate_seq_inc_count);
#endif
    if (waiters_zero != 0) {
        (void)arcx_plat_atomic_u32_inc_seq(&c->drain_seq);
#if defined(ARCX_INTERNAL_TESTS)
        coord_cnt_inc(&c->test_cnt.drain_seq_inc_count);
#endif
    }
#if defined(ARCX_INTERNAL_TESTS)
    coord_pause(ARCX_COORD_PAUSE_AFTER_INC_SEQ_BEFORE_END_COMMIT, c);
#endif
    if (arcx_coord_end_commit(c, &p, NULL) != ARCX_COORD_CTRL_OK) {
        return ARCX_COORD_STATUS_INTERNAL;
    }
    return ARCX_COORD_STATUS_OK;
}

arcx_coord_status arcx_coord_sf_budget_wait_step(
    struct arcx_backend_coordinator *c,
    uint32_t seen_seq,
    const arcx_context *opt_ctx,
    uint64_t start_ns,
    uint32_t slice_ms,
    int *out_seq_changed
) {
    arcx_coord_commit_permit p = ARCX_COORD_COMMIT_PERMIT_INIT;
    coord_ctx_check_rc crc;
    uint32_t cur_seq;

    if (out_seq_changed != NULL) {
        *out_seq_changed = 0;
    }
    if (c == NULL || out_seq_changed == NULL ||
        slice_ms > ARCX_COORD_WAIT_SLICE_MAX_MS) {
        return ARCX_COORD_STATUS_INVALID_ARG;
    }

    crc = coord_check_ctx_deadline(opt_ctx, start_ns);
    if (crc != COORD_CTX_OK) {
        if (crc == COORD_CTX_CLOCK_FAIL) {
            (void)arcx_coord_latch_poison(c);
        }
        return coord_map_ctx_rc(crc);
    }

    if (arcx_plat_wait_slice_ms(slice_ms) != 0) {
        (void)arcx_coord_latch_poison(c);
        return ARCX_COORD_STATUS_INTERNAL;
    }

    if (arcx_coord_begin_commit(c, 0, &p) != ARCX_COORD_CTRL_OK) {
        return ARCX_COORD_STATUS_INTERNAL;
    }

    cur_seq = arcx_plat_atomic_u32_load_seq(&c->sf_budget_seq);
    *out_seq_changed = (cur_seq != seen_seq) ? 1 : 0;
    if (arcx_coord_end_commit(c, &p, NULL) != ARCX_COORD_CTRL_OK) {
        *out_seq_changed = 0;
        return ARCX_COORD_STATUS_INTERNAL;
    }
    return ARCX_COORD_STATUS_OK;
}

arcx_coord_status arcx_coord_in_flight_release(
    struct arcx_backend_coordinator *c,
    uint64_t cache_key_hash,
    uint64_t start_epoch
) {
    arcx_coord_commit_permit p = ARCX_COORD_COMMIT_PERMIT_INIT;
    arcx_coord_lock_status lrc;
    uint32_t i;
    int matched = 0;
    int became_zero = 0;

    if (c == NULL) {
        return ARCX_COORD_STATUS_INVALID_ARG;
    }

    if (arcx_coord_begin_commit(c, 1, &p) != ARCX_COORD_CTRL_OK) {
        return ARCX_COORD_STATUS_INTERNAL;
    }

    lrc = arcx_coord_mutex_lock_or_poison(
        c,
        &c->cache_mutex,
        &p,
        NULL,
        0u,
        ARCX_COORD_LOCK_MAX_WAIT_MS
    );
    if (lrc != ARCX_COORD_LOCK_OK) {
        if (lrc == ARCX_COORD_LOCK_ERR_SLEEP_FAIL ||
            lrc == ARCX_COORD_LOCK_ERR_CLOCK_FAIL) {
            (void)arcx_coord_latch_poison(c);
        }
        (void)arcx_coord_end_commit(c, &p, NULL);
        return ARCX_COORD_STATUS_INTERNAL;
    }

    /* V1E-H-04 invariant guards BEFORE iterating slots. */
    if ((c->in_flight_slots == NULL && c->in_flight_cap > 0u) ||
        (c->in_flight_cap == 0u && c->in_flight_count > 0u)) {
        if (arcx_plat_mutex_unlock(&c->cache_mutex) == 0) {
#if defined(ARCX_INTERNAL_TESTS)
            coord_cnt_inc(&c->test_cnt.cache_unlock_count);
#endif
        }
        (void)arcx_coord_latch_poison(c);
        (void)arcx_coord_end_commit(c, &p, NULL);
        return ARCX_COORD_STATUS_INTERNAL;
    }

    if (c->in_flight_cap == 0u && c->in_flight_count == 0u) {
        if (arcx_plat_mutex_unlock(&c->cache_mutex) != 0) {
            (void)arcx_coord_latch_poison(c);
            (void)arcx_coord_end_commit(c, &p, NULL);
            return ARCX_COORD_STATUS_INTERNAL;
        }
#if defined(ARCX_INTERNAL_TESTS)
        coord_cnt_inc(&c->test_cnt.cache_unlock_count);
#endif
        if (arcx_coord_end_commit(c, &p, NULL) != ARCX_COORD_CTRL_OK) {
            return ARCX_COORD_STATUS_INTERNAL;
        }
        return ARCX_COORD_STATUS_OK;
    }

    for (i = 0u; i < c->in_flight_cap; i++) {
        arcx_coord_in_flight_slot *slot = &c->in_flight_slots[i];
        if (slot->in_use == 1u &&
            slot->cache_key_hash == cache_key_hash &&
            slot->start_epoch == start_epoch) {
            if (c->in_flight_count == 0u) {
                if (arcx_plat_mutex_unlock(&c->cache_mutex) == 0) {
#if defined(ARCX_INTERNAL_TESTS)
                    coord_cnt_inc(&c->test_cnt.cache_unlock_count);
#endif
                }
                (void)arcx_coord_latch_poison(c);
                (void)arcx_coord_end_commit(c, &p, NULL);
                return ARCX_COORD_STATUS_INTERNAL;
            }
#if defined(ARCX_INTERNAL_TESTS)
            coord_pause(ARCX_COORD_PAUSE_AFTER_LOCK_BEFORE_WRITE, c);
#endif
            memset(slot, 0, sizeof(*slot));
            c->in_flight_count--;
            became_zero = (c->in_flight_count == 0u) ? 1 : 0;
            matched = 1;
            break;
        }
    }

    if (matched == 0) {
        if (arcx_plat_mutex_unlock(&c->cache_mutex) != 0) {
            (void)arcx_coord_latch_poison(c);
            (void)arcx_coord_end_commit(c, &p, NULL);
            return ARCX_COORD_STATUS_INTERNAL;
        }
#if defined(ARCX_INTERNAL_TESTS)
        coord_cnt_inc(&c->test_cnt.cache_unlock_count);
#endif
        if (arcx_coord_end_commit(c, &p, NULL) != ARCX_COORD_CTRL_OK) {
            return ARCX_COORD_STATUS_INTERNAL;
        }
        return ARCX_COORD_STATUS_OK;
    }

#if defined(ARCX_INTERNAL_TESTS)
    coord_cnt_inc(&c->test_cnt.shared_write_count);
    coord_pause(ARCX_COORD_PAUSE_AFTER_SHARED_WRITE_BEFORE_UNLOCK, c);
#endif
    if (arcx_plat_mutex_unlock(&c->cache_mutex) != 0) {
        (void)arcx_coord_latch_poison(c);
        (void)arcx_coord_end_commit(c, &p, NULL);
        return ARCX_COORD_STATUS_INTERNAL;
    }
#if defined(ARCX_INTERNAL_TESTS)
    coord_cnt_inc(&c->test_cnt.cache_unlock_count);
    coord_pause(ARCX_COORD_PAUSE_AFTER_UNLOCK_BEFORE_INC_SEQ, c);
#endif
    (void)arcx_plat_atomic_u32_inc_seq(&c->sf_budget_seq);
#if defined(ARCX_INTERNAL_TESTS)
    coord_cnt_inc(&c->test_cnt.sf_budget_seq_inc_count);
#endif
    if (became_zero != 0) {
        (void)arcx_plat_atomic_u32_inc_seq(&c->drain_seq);
#if defined(ARCX_INTERNAL_TESTS)
        coord_cnt_inc(&c->test_cnt.drain_seq_inc_count);
#endif
    }
#if defined(ARCX_INTERNAL_TESTS)
    coord_pause(ARCX_COORD_PAUSE_AFTER_INC_SEQ_BEFORE_END_COMMIT, c);
#endif
    if (arcx_coord_end_commit(c, &p, NULL) != ARCX_COORD_CTRL_OK) {
        return ARCX_COORD_STATUS_INTERNAL;
    }
    return ARCX_COORD_STATUS_OK;
}

arcx_coord_status arcx_coord_budget_try_reserve(
    struct arcx_backend_coordinator *c,
    uint64_t bytes,
    const arcx_context *opt_ctx,
    uint64_t ctx_start_ns,
    int *out_acquired
) {
    arcx_coord_commit_permit p = ARCX_COORD_COMMIT_PERMIT_INIT;
    coord_ctx_check_rc crc;
    arcx_coord_lock_status lrc;

    if (out_acquired != NULL) {
        *out_acquired = 0;
    }
    if (c == NULL || out_acquired == NULL) {
        return ARCX_COORD_STATUS_INVALID_ARG;
    }

    crc = coord_check_ctx_deadline(opt_ctx, ctx_start_ns);
    if (crc != COORD_CTX_OK) {
        if (crc == COORD_CTX_CLOCK_FAIL) {
            (void)arcx_coord_latch_poison(c);
        }
        return coord_map_ctx_rc(crc);
    }

    /* V1E-H-03: bytes == 0 still enforces ACTIVE state via transient permit. */
    if (bytes == 0u) {
        if (arcx_coord_begin_commit(c, 0, &p) != ARCX_COORD_CTRL_OK) {
            return ARCX_COORD_STATUS_INTERNAL;
        }
        if (arcx_coord_end_commit(c, &p, NULL) != ARCX_COORD_CTRL_OK) {
            *out_acquired = 0;
            return ARCX_COORD_STATUS_INTERNAL;
        }
        *out_acquired = 1;
        return ARCX_COORD_STATUS_OK;
    }

    if (bytes > ARCX_COORD_PROBE_SINGLE_CAP_BYTES) {
        return ARCX_COORD_STATUS_RESOURCE_LIMIT;
    }

    if (arcx_coord_begin_commit(c, 0, &p) != ARCX_COORD_CTRL_OK) {
        return ARCX_COORD_STATUS_INTERNAL;
    }

    lrc = arcx_coord_mutex_lock_or_poison(
        c,
        &c->cache_mutex,
        &p,
        opt_ctx,
        ctx_start_ns,
        ARCX_COORD_LOCK_MAX_WAIT_MS
    );
    if (lrc != ARCX_COORD_LOCK_OK) {
        if (lrc == ARCX_COORD_LOCK_ERR_SLEEP_FAIL ||
            lrc == ARCX_COORD_LOCK_ERR_CLOCK_FAIL) {
            (void)arcx_coord_latch_poison(c);
            (void)arcx_coord_end_commit(c, &p, NULL);
            return ARCX_COORD_STATUS_INTERNAL;
        }
        if (arcx_coord_end_commit(c, &p, NULL) != ARCX_COORD_CTRL_OK) {
            *out_acquired = 0;
            return ARCX_COORD_STATUS_INTERNAL;
        }
        return coord_map_lock_rc_no_reg(lrc);
    }

    /* Overflow guard (V11-L-02: unlock != 0 poisons before end_commit). */
    if (bytes > UINT64_MAX - c->active_probe_budget_bytes) {
        if (arcx_plat_mutex_unlock(&c->cache_mutex) != 0) {
            *out_acquired = 0;
            (void)arcx_coord_latch_poison(c);
            /* IR-L-02: already poisoned and returning INTERNAL. */
            (void)arcx_coord_end_commit(c, &p, NULL);
            return ARCX_COORD_STATUS_INTERNAL;
        }
#if defined(ARCX_INTERNAL_TESTS)
        coord_cnt_inc(&c->test_cnt.cache_unlock_count);
#endif
        if (arcx_coord_end_commit(c, &p, NULL) != ARCX_COORD_CTRL_OK) {
            *out_acquired = 0;
            return ARCX_COORD_STATUS_INTERNAL;
        }
        return ARCX_COORD_STATUS_RESOURCE_LIMIT;
    }

    /* Global cap: cooperative backoff (*out_acquired stays 0, return OK). */
    if (c->active_probe_budget_bytes + bytes > ARCX_COORD_PROBE_GLOBAL_CAP_BYTES) {
        if (arcx_plat_mutex_unlock(&c->cache_mutex) != 0) {
            *out_acquired = 0;
            (void)arcx_coord_latch_poison(c);
            /* IR-L-02: already poisoned and returning INTERNAL. */
            (void)arcx_coord_end_commit(c, &p, NULL);
            return ARCX_COORD_STATUS_INTERNAL;
        }
#if defined(ARCX_INTERNAL_TESTS)
        coord_cnt_inc(&c->test_cnt.cache_unlock_count);
#endif
        if (arcx_coord_end_commit(c, &p, NULL) != ARCX_COORD_CTRL_OK) {
            *out_acquired = 0;
            return ARCX_COORD_STATUS_INTERNAL;
        }
        return ARCX_COORD_STATUS_OK;
    }

#if defined(ARCX_INTERNAL_TESTS)
    coord_pause(ARCX_COORD_PAUSE_AFTER_LOCK_BEFORE_WRITE, c);
#endif
    c->active_probe_budget_bytes += bytes;
#if defined(ARCX_INTERNAL_TESTS)
    coord_cnt_inc(&c->test_cnt.shared_write_count);
    coord_pause(ARCX_COORD_PAUSE_AFTER_SHARED_WRITE_BEFORE_UNLOCK, c);
#endif

    if (arcx_plat_mutex_unlock(&c->cache_mutex) != 0) {
        *out_acquired = 0;
        (void)arcx_coord_latch_poison(c);
        (void)arcx_coord_end_commit(c, &p, NULL);
        return ARCX_COORD_STATUS_INTERNAL;
    }
#if defined(ARCX_INTERNAL_TESTS)
    coord_cnt_inc(&c->test_cnt.cache_unlock_count);
    coord_pause(ARCX_COORD_PAUSE_BEFORE_END_COMMIT, c);
#endif
    if (arcx_coord_end_commit(c, &p, NULL) != ARCX_COORD_CTRL_OK) {
        *out_acquired = 0;
        return ARCX_COORD_STATUS_INTERNAL;
    }
    *out_acquired = 1;
    return ARCX_COORD_STATUS_OK;
}

arcx_coord_status arcx_coord_budget_release(
    struct arcx_backend_coordinator *c,
    uint64_t bytes
) {
    arcx_coord_commit_permit p = ARCX_COORD_COMMIT_PERMIT_INIT;
    arcx_coord_lock_status lrc;
    int became_zero;

    if (c == NULL) {
        return ARCX_COORD_STATUS_INVALID_ARG;
    }
    if (bytes == 0u) {
        return ARCX_COORD_STATUS_OK;
    }

    if (arcx_coord_begin_commit(c, 1, &p) != ARCX_COORD_CTRL_OK) {
        return ARCX_COORD_STATUS_INTERNAL;
    }

    lrc = arcx_coord_mutex_lock_or_poison(
        c,
        &c->cache_mutex,
        &p,
        NULL,
        0u,
        ARCX_COORD_LOCK_MAX_WAIT_MS
    );
    if (lrc != ARCX_COORD_LOCK_OK) {
        if (lrc == ARCX_COORD_LOCK_ERR_SLEEP_FAIL ||
            lrc == ARCX_COORD_LOCK_ERR_CLOCK_FAIL) {
            (void)arcx_coord_latch_poison(c);
        }
        (void)arcx_coord_end_commit(c, &p, NULL);
        return ARCX_COORD_STATUS_INTERNAL;
    }

    /* Underflow guard: leave balance unchanged, unlock, latch_poison. */
    if (bytes > c->active_probe_budget_bytes) {
        if (arcx_plat_mutex_unlock(&c->cache_mutex) == 0) {
#if defined(ARCX_INTERNAL_TESTS)
            coord_cnt_inc(&c->test_cnt.cache_unlock_count);
#endif
        }
        (void)arcx_coord_latch_poison(c);
        /* IR-L-02: already poisoned and returning INTERNAL. */
        (void)arcx_coord_end_commit(c, &p, NULL);
        return ARCX_COORD_STATUS_INTERNAL;
    }

#if defined(ARCX_INTERNAL_TESTS)
    coord_pause(ARCX_COORD_PAUSE_AFTER_LOCK_BEFORE_WRITE, c);
#endif
    c->active_probe_budget_bytes -= bytes;
    became_zero = (c->active_probe_budget_bytes == 0u) ? 1 : 0;
#if defined(ARCX_INTERNAL_TESTS)
    coord_cnt_inc(&c->test_cnt.shared_write_count);
    coord_pause(ARCX_COORD_PAUSE_AFTER_SHARED_WRITE_BEFORE_UNLOCK, c);
#endif

    if (arcx_plat_mutex_unlock(&c->cache_mutex) != 0) {
        (void)arcx_coord_latch_poison(c);
        /* IR-L-02: already poisoned and returning INTERNAL. */
        (void)arcx_coord_end_commit(c, &p, NULL);
        return ARCX_COORD_STATUS_INTERNAL;
    }
#if defined(ARCX_INTERNAL_TESTS)
    coord_cnt_inc(&c->test_cnt.cache_unlock_count);
    coord_pause(ARCX_COORD_PAUSE_AFTER_UNLOCK_BEFORE_INC_SEQ, c);
#endif
    (void)arcx_plat_atomic_u32_inc_seq(&c->sf_budget_seq);
#if defined(ARCX_INTERNAL_TESTS)
    coord_cnt_inc(&c->test_cnt.sf_budget_seq_inc_count);
#endif
    if (became_zero != 0) {
        (void)arcx_plat_atomic_u32_inc_seq(&c->drain_seq);
#if defined(ARCX_INTERNAL_TESTS)
        coord_cnt_inc(&c->test_cnt.drain_seq_inc_count);
#endif
    }
#if defined(ARCX_INTERNAL_TESTS)
    coord_pause(ARCX_COORD_PAUSE_AFTER_INC_SEQ_BEFORE_END_COMMIT, c);
#endif
    if (arcx_coord_end_commit(c, &p, NULL) != ARCX_COORD_CTRL_OK) {
        return ARCX_COORD_STATUS_INTERNAL;
    }
    return ARCX_COORD_STATUS_OK;
}
