/*
 * ARCX P1-03-02 Coordinator Layer 2a — Shutdown & Transactional Reset
 *
 * Implements:
 *   - arcx_coord_shutdown() (5-field quiescence Steps 0..4, fixed destroy order
 *     cache_mutex then zip_gate_mutex, stop on first error)
 *   - arcx_coord_reset_after_external_join() (Option A external-join Reset R1..R7)
 *
 * Strictly ISO C11; zero OS-specific conditional branches; all control-word and
 * quarantine-reason accesses go strictly through coord_state.c Layer 1 helpers.
 */

#include "coord/coord_internal.h"

#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

extern uint64_t arcx_coord_now_ns_internal(void);

#if defined(ARCX_INTERNAL_TESTS)
extern void arcx_coord_fire_pause_internal(
    arcx_coord_pause_point point,
    struct arcx_backend_coordinator *c
);
extern arcx_coord_destroy_order arcx_coord_get_destroy_order_internal(void);
extern int arcx_coord_maybe_mutex_fault_internal(
    arcx_coord_mutex_role role,
    arcx_coord_fault_phase phase,
    uint32_t call_ordinal,
    int *out_rc,
    arcx_os_error_domain *out_domain,
    int64_t *out_os_code
);
extern void arcx_coord_test_cnt_inc_internal(arcx_plat_atomic_u32 *field);
#endif

static int is_posix_ebusy(const arcx_coord_destroy_diag *d) {
#if defined(EBUSY)
    if (d != NULL &&
        d->rc != 0 &&
        d->domain == ARCX_OS_ERR_DOMAIN_POSIX_ERRNO &&
        d->os_code == (int64_t)EBUSY) {
        return 1;
    }
#else
    (void)d;
#endif
    return 0;
}

static arcx_coord_status map_quarantined_status(
    struct arcx_backend_coordinator *c
) {
    arcx_coord_quarantine_reason reason = arcx_coord_get_quarantine_reason(c);

    switch (reason) {
        case ARCX_COORD_QREASON_SHUTDOWN_TIMEOUT:
            return ARCX_COORD_STATUS_BUSY;
        case ARCX_COORD_QREASON_PARTIAL_DESTROY_FAILED:
            if (is_posix_ebusy(&c->rc_cache_destroy) ||
                is_posix_ebusy(&c->rc_zip_destroy)) {
                return ARCX_COORD_STATUS_BUSY;
            }
            return ARCX_COORD_STATUS_INTERNAL;
        case ARCX_COORD_QREASON_CLOCK_ERROR:
        case ARCX_COORD_QREASON_SHUTDOWN_SLEEP_ERROR:
        case ARCX_COORD_QREASON_RESET_REINIT_FAILED:
        case ARCX_COORD_QREASON_NONE:
        default:
            return ARCX_COORD_STATUS_INTERNAL;
    }
}

static arcx_coord_status map_observed_state(
    struct arcx_backend_coordinator *c,
    arcx_coord_state st
) {
    switch (st) {
        case ARCX_COORD_UNINIT:
            return ARCX_COORD_STATUS_INVALID_ARG;
        case ARCX_COORD_DRAINING:
        case ARCX_COORD_FINALIZING:
            return ARCX_COORD_STATUS_BUSY;
        case ARCX_COORD_DESTROYED:
            return ARCX_COORD_STATUS_OK;
        case ARCX_COORD_QUARANTINED:
            return map_quarantined_status(c);
        case ARCX_COORD_POISONING:
        case ARCX_COORD_POISONED:
        case ARCX_COORD_ACTIVE:
        default:
            return ARCX_COORD_STATUS_INTERNAL;
    }
}

static arcx_coord_status rereading_map_state(
    struct arcx_backend_coordinator *c
) {
    arcx_coord_state st = ARCX_COORD_UNINIT;
    if (arcx_coord_get_ctrl_snapshot(c, &st, NULL) != ARCX_COORD_CTRL_OK) {
        return ARCX_COORD_STATUS_INTERNAL;
    }
    return map_observed_state(c, st);
}

static arcx_coord_status fail_with_quarantine(
    struct arcx_backend_coordinator *c,
    arcx_coord_quarantine_reason reason,
    arcx_coord_status won_status
) {
    arcx_coord_ctrl_status lrc = arcx_coord_latch_quarantine_reason(c, reason);
    arcx_coord_ctrl_status qrc = arcx_coord_try_quarantine(c);

    if (qrc == ARCX_COORD_CTRL_OK) {
        if (lrc == ARCX_COORD_CTRL_OK) {
            return won_status;
        }
        return map_quarantined_status(c);
    }
    return rereading_map_state(c);
}

/*
 * Pure monotonic budget check (does not mutate `c`, safe while holding permit).
 * Returns 0 with `*out_remaining_ms` in [1, ARCX_COORD_LOCK_MAX_WAIT_MS], or -1
 * with `*out_reason` set to CLOCK_ERROR or SHUTDOWN_TIMEOUT.
 */
static int eval_shutdown_budget(
    uint64_t start_ns,
    uint32_t *out_remaining_ms,
    arcx_coord_quarantine_reason *out_reason
) {
    uint64_t now_ns = arcx_coord_now_ns_internal();
    if (now_ns == 0u || now_ns < start_ns) {
        if (out_reason != NULL) {
            *out_reason = ARCX_COORD_QREASON_CLOCK_ERROR;
        }
        return -1;
    }

    uint64_t elapsed_ms = (now_ns - start_ns) / UINT64_C(1000000);
    if (elapsed_ms >= (uint64_t)ARCX_COORD_LOCK_MAX_WAIT_MS) {
        if (out_reason != NULL) {
            *out_reason = ARCX_COORD_QREASON_SHUTDOWN_TIMEOUT;
        }
        return -1;
    }

    if (out_remaining_ms != NULL) {
        *out_remaining_ms =
            (uint32_t)((uint64_t)ARCX_COORD_LOCK_MAX_WAIT_MS - elapsed_ms);
    }
    return 0;
}

static arcx_coord_status reason_to_won_status(
    arcx_coord_quarantine_reason reason
) {
    if (reason == ARCX_COORD_QREASON_SHUTDOWN_TIMEOUT) {
        return ARCX_COORD_STATUS_BUSY;
    }
    return ARCX_COORD_STATUS_INTERNAL;
}

static int shutdown_unlock_mutex(
    struct arcx_backend_coordinator *c,
    arcx_plat_mutex *m,
    arcx_coord_mutex_role role
) {
#if !defined(ARCX_INTERNAL_TESTS)
    (void)role;
#endif
    if (arcx_plat_mutex_unlock(m) != 0) {
        /* Never retry unlock; latch poison fail-closed. */
        (void)arcx_coord_latch_poison(c);
        return -1;
    }
#if defined(ARCX_INTERNAL_TESTS)
    if (role == ARCX_COORD_MUTEX_CACHE) {
        arcx_coord_test_cnt_inc_internal(&c->test_cnt.cache_unlock_count);
    } else if (role == ARCX_COORD_MUTEX_ZIP) {
        arcx_coord_test_cnt_inc_internal(&c->test_cnt.zip_unlock_count);
    }
#endif
    return 0;
}

static int shutdown_sleep_slice(
    struct arcx_backend_coordinator *c,
    arcx_coord_status *out_status
) {
    if (arcx_plat_wait_slice_ms(ARCX_COORD_WAIT_SLICE_MAX_MS) != 0) {
        *out_status = fail_with_quarantine(
            c,
            ARCX_COORD_QREASON_SHUTDOWN_SLEEP_ERROR,
            ARCX_COORD_STATUS_INTERNAL
        );
        return -1;
    }
    return 0;
}

/*
 * Checks one mutex domain (Step 1: CACHE, Step 2: ZIP) under a single
 * stack-scoped CLEANUP permit with a single `cleanup:` exit label.
 *
 * Returns:
 *   0: check completed cleanly; `*out_quiet` is 1 if both domain fields are 0.
 *   1: caller must immediately return `*out_status` (0 locks, 0 permits held).
 *   2: transient begin_commit overflow; caller should sleep unlocked & retry.
 */
static int shutdown_check_domain(
    struct arcx_backend_coordinator *c,
    arcx_coord_mutex_role role,
    uint64_t start_ns,
    int *out_quiet,
    arcx_coord_status *out_status
) {
    arcx_coord_commit_permit p = ARCX_COORD_COMMIT_PERMIT_INIT;
    arcx_plat_mutex *m =
        (role == ARCX_COORD_MUTEX_CACHE) ? &c->cache_mutex : &c->zip_gate_mutex;
    arcx_coord_ctrl_status bc_rc = arcx_coord_begin_commit(c, 1, &p);

    if (bc_rc != ARCX_COORD_CTRL_OK) {
        switch (bc_rc) {
            case ARCX_COORD_CTRL_ERR_COMMIT_OVERFLOW:
                return 2;
            case ARCX_COORD_CTRL_ERR_POISONED:
                *out_status = ARCX_COORD_STATUS_INTERNAL;
                return 1;
            case ARCX_COORD_CTRL_ERR_QUARANTINED:
                *out_status = map_quarantined_status(c);
                return 1;
            case ARCX_COORD_CTRL_ERR_NOT_ACTIVE:
                *out_status = rereading_map_state(c);
                return 1;
            case ARCX_COORD_CTRL_ERR_DRAINING:
            case ARCX_COORD_CTRL_ERR_INVALID_PERMIT:
            case ARCX_COORD_CTRL_ERR_INVALID_ARG:
            case ARCX_COORD_CTRL_ERR_UNDERFLOW:
            case ARCX_COORD_CTRL_ERR_ALREADY_STATE:
            case ARCX_COORD_CTRL_ERR_RESET_INIT_FAILED:
            case ARCX_COORD_CTRL_ERR_RESET_QUARANTINED:
            case ARCX_COORD_CTRL_OK:
            default:
                *out_status = ARCX_COORD_STATUS_INTERNAL;
                return 1;
        }
    }

    arcx_coord_lock_status lrc = ARCX_COORD_LOCK_OK;
    arcx_coord_quarantine_reason budget_reason = ARCX_COORD_QREASON_NONE;
    arcx_coord_ctrl_status end_rc = ARCX_COORD_CTRL_OK;
    arcx_coord_state post_state = ARCX_COORD_DRAINING;
    uint32_t remaining_ms = 0u;
    int budget_failed = 0;
    int unlock_failed = 0;
    int quiet = 0;

    if (eval_shutdown_budget(start_ns, &remaining_ms, &budget_reason) != 0) {
        budget_failed = 1;
        goto cleanup;
    }

    lrc = arcx_coord_mutex_lock_or_poison(c, m, &p, NULL, 0u, remaining_ms);
    if (lrc != ARCX_COORD_LOCK_OK) {
        goto cleanup;
    }

    if (role == ARCX_COORD_MUTEX_CACHE) {
        quiet = (c->in_flight_count == 0u &&
                 c->active_probe_budget_bytes == 0u) ? 1 : 0;
    } else {
        quiet = (c->zip_gate_busy == 0u &&
                 c->zip_gate_waiters == 0u) ? 1 : 0;
    }

    if (shutdown_unlock_mutex(c, m, role) != 0) {
        unlock_failed = 1;
        goto cleanup;
    }

cleanup:
    if (p.active != 0u) {
        end_rc = arcx_coord_end_commit(c, &p, &post_state);
    }

    if (unlock_failed != 0 || end_rc != ARCX_COORD_CTRL_OK) {
        *out_status = ARCX_COORD_STATUS_INTERNAL;
        return 1;
    }

    if (post_state == ARCX_COORD_POISONING ||
        post_state == ARCX_COORD_POISONED) {
        *out_status = ARCX_COORD_STATUS_INTERNAL;
        return 1;
    }
    if (post_state == ARCX_COORD_QUARANTINED) {
        *out_status = map_quarantined_status(c);
        return 1;
    }

    if (budget_failed != 0) {
        *out_status = fail_with_quarantine(
            c,
            budget_reason,
            reason_to_won_status(budget_reason)
        );
        return 1;
    }

    if (lrc != ARCX_COORD_LOCK_OK) {
        switch (lrc) {
            case ARCX_COORD_LOCK_ERR_BUSY_TIMEOUT:
                *out_status = fail_with_quarantine(
                    c,
                    ARCX_COORD_QREASON_SHUTDOWN_TIMEOUT,
                    ARCX_COORD_STATUS_BUSY
                );
                return 1;
            case ARCX_COORD_LOCK_ERR_CLOCK_FAIL:
                *out_status = fail_with_quarantine(
                    c,
                    ARCX_COORD_QREASON_CLOCK_ERROR,
                    ARCX_COORD_STATUS_INTERNAL
                );
                return 1;
            case ARCX_COORD_LOCK_ERR_SLEEP_FAIL:
                *out_status = fail_with_quarantine(
                    c,
                    ARCX_COORD_QREASON_SHUTDOWN_SLEEP_ERROR,
                    ARCX_COORD_STATUS_INTERNAL
                );
                return 1;
            case ARCX_COORD_LOCK_ERR_QUARANTINED:
            case ARCX_COORD_LOCK_ERR_NOT_ACTIVE:
                *out_status = rereading_map_state(c);
                return 1;
            case ARCX_COORD_LOCK_ERR_POISONED:
            case ARCX_COORD_LOCK_ERR_TRYLOCK_FAIL:
            case ARCX_COORD_LOCK_ERR_INVALID_ARG:
            case ARCX_COORD_LOCK_ERR_CANCELLED:
            case ARCX_COORD_LOCK_ERR_DEADLINE:
            case ARCX_COORD_LOCK_ERR_CTX_START_MISSING:
            case ARCX_COORD_LOCK_OK:
            default:
                *out_status = ARCX_COORD_STATUS_INTERNAL;
                return 1;
        }
    }

    *out_quiet = quiet;
    return 0;
}

static int shutdown_destroy_one(
    struct arcx_backend_coordinator *c,
    arcx_coord_mutex_role role,
    arcx_coord_destroy_diag *out_diag
) {
    arcx_plat_mutex *m =
        (role == ARCX_COORD_MUTEX_CACHE) ? &c->cache_mutex : &c->zip_gate_mutex;
    arcx_mutex_life *life_ptr =
        (role == ARCX_COORD_MUTEX_CACHE) ? &c->cache_life : &c->zip_gate_life;
    arcx_coord_destroy_diag *diag_ptr =
        (role == ARCX_COORD_MUTEX_CACHE) ? &c->rc_cache_destroy : &c->rc_zip_destroy;

    int rc = 0;
    arcx_os_error_domain dom = ARCX_OS_ERR_DOMAIN_NONE;
    int64_t code = 0;

#if defined(ARCX_INTERNAL_TESTS)
    if (role == ARCX_COORD_MUTEX_CACHE) {
        arcx_coord_test_cnt_inc_internal(&c->test_cnt.cache_destroy_count);
    } else {
        arcx_coord_test_cnt_inc_internal(&c->test_cnt.zip_destroy_count);
    }
    if (arcx_coord_maybe_mutex_fault_internal(
            role,
            ARCX_COORD_FAULT_PHASE_SHUTDOWN_DESTROY,
            0u,
            &rc,
            &dom,
            &code
        ) == 0) {
        rc = arcx_plat_mutex_destroy(m);
        if (rc != 0) {
            arcx_plat_capture_os_error(&dom, &code);
        }
    }
#else
    rc = arcx_plat_mutex_destroy(m);
    if (rc != 0) {
        arcx_plat_capture_os_error(&dom, &code);
    }
#endif

    if (rc == 0) {
        *life_ptr = ARCX_MUTEX_LIFE_DESTROYED;
        diag_ptr->rc = 0;
        diag_ptr->domain = ARCX_OS_ERR_DOMAIN_NONE;
        diag_ptr->os_code = 0;
        if (out_diag != NULL) {
            *out_diag = *diag_ptr;
        }
        return 0;
    }

    /* Keep m->initialized at its pre-call value on destroy failure. */
    *life_ptr = ARCX_MUTEX_LIFE_DESTROY_FAILED;
    diag_ptr->rc = (int32_t)rc;
    diag_ptr->domain = dom;
    diag_ptr->os_code = code;
    if (out_diag != NULL) {
        *out_diag = *diag_ptr;
    }
    return -1;
}

arcx_coord_status arcx_coord_shutdown(struct arcx_backend_coordinator *c) {
    if (c == NULL) {
        return ARCX_COORD_STATUS_INVALID_ARG;
    }

    arcx_coord_ctrl_status drc = arcx_coord_begin_drain(c);
    if (drc != ARCX_COORD_CTRL_OK) {
        switch (drc) {
            case ARCX_COORD_CTRL_ERR_DRAINING:
                return ARCX_COORD_STATUS_BUSY;
            case ARCX_COORD_CTRL_ERR_NOT_ACTIVE:
                return rereading_map_state(c);
            case ARCX_COORD_CTRL_ERR_QUARANTINED:
                return map_quarantined_status(c);
            case ARCX_COORD_CTRL_ERR_POISONED:
                return ARCX_COORD_STATUS_INTERNAL;
            case ARCX_COORD_CTRL_ERR_INVALID_ARG:
                return ARCX_COORD_STATUS_INVALID_ARG;
            case ARCX_COORD_CTRL_ERR_COMMIT_OVERFLOW:
            case ARCX_COORD_CTRL_ERR_INVALID_PERMIT:
            case ARCX_COORD_CTRL_ERR_UNDERFLOW:
            case ARCX_COORD_CTRL_ERR_ALREADY_STATE:
            case ARCX_COORD_CTRL_ERR_RESET_INIT_FAILED:
            case ARCX_COORD_CTRL_ERR_RESET_QUARANTINED:
            case ARCX_COORD_CTRL_OK:
            default:
                return ARCX_COORD_STATUS_INTERNAL;
        }
    }

    uint64_t start_ns = arcx_coord_now_ns_internal();
    if (start_ns == 0u) {
        return fail_with_quarantine(
            c,
            ARCX_COORD_QREASON_CLOCK_ERROR,
            ARCX_COORD_STATUS_INTERNAL
        );
    }

    for (;;) {
        arcx_coord_quarantine_reason budget_reason = ARCX_COORD_QREASON_NONE;
        arcx_coord_status status = ARCX_COORD_STATUS_INTERNAL;
        arcx_coord_state st = ARCX_COORD_UNINIT;
        uint32_t commits = 0u;
        int quiet = 0;
        int step_rc = 0;

        /* Step 0: wait for (DRAINING, 0) without holding any lock or permit. */
        if (eval_shutdown_budget(start_ns, NULL, &budget_reason) != 0) {
            return fail_with_quarantine(
                c,
                budget_reason,
                reason_to_won_status(budget_reason)
            );
        }

        if (arcx_coord_get_ctrl_snapshot(c, &st, &commits) != ARCX_COORD_CTRL_OK) {
            return ARCX_COORD_STATUS_INTERNAL;
        }
        if (st != ARCX_COORD_DRAINING) {
            return map_observed_state(c, st);
        }
        if (commits != 0u) {
            if (shutdown_sleep_slice(c, &status) != 0) {
                return status;
            }
            continue;
        }

        /* Step 1: cache_mutex (in_flight_count == 0 && active_probe_budget_bytes == 0). */
        step_rc = shutdown_check_domain(
            c,
            ARCX_COORD_MUTEX_CACHE,
            start_ns,
            &quiet,
            &status
        );
        if (step_rc == 1) {
            return status;
        }
        if (step_rc == 2 || quiet == 0) {
            if (shutdown_sleep_slice(c, &status) != 0) {
                return status;
            }
            continue;
        }

        /* Step 2: zip_gate_mutex (zip_gate_busy == 0 && zip_gate_waiters == 0). */
        step_rc = shutdown_check_domain(
            c,
            ARCX_COORD_MUTEX_ZIP,
            start_ns,
            &quiet,
            &status
        );
        if (step_rc == 1) {
            return status;
        }
        if (step_rc == 2 || quiet == 0) {
            if (shutdown_sleep_slice(c, &status) != 0) {
                return status;
            }
            continue;
        }

#if defined(ARCX_INTERNAL_TESTS)
        arcx_coord_fire_pause_internal(
            ARCX_COORD_PAUSE_AFTER_STEP2_BEFORE_STEP3,
            c
        );
#endif

        /* Step 3: exclusive transition (DRAINING, 0) -> (FINALIZING, 0). */
        if (arcx_coord_begin_finalize(c) != ARCX_COORD_CTRL_OK) {
            if (arcx_coord_get_ctrl_snapshot(c, &st, NULL) != ARCX_COORD_CTRL_OK) {
                return ARCX_COORD_STATUS_INTERNAL;
            }
            if (st == ARCX_COORD_DRAINING) {
                continue;
            }
            return map_observed_state(c, st);
        }

        break;
    }

    /* Step 4: fixed destroy order (cache_mutex then zip_gate_mutex); stop on first error. */
    arcx_coord_mutex_role first_role = ARCX_COORD_MUTEX_CACHE;
    arcx_coord_mutex_role second_role = ARCX_COORD_MUTEX_ZIP;
#if defined(ARCX_INTERNAL_TESTS)
    if (arcx_coord_get_destroy_order_internal() == ARCX_COORD_DESTROY_ORDER_ZIP_FIRST) {
        first_role = ARCX_COORD_MUTEX_ZIP;
        second_role = ARCX_COORD_MUTEX_CACHE;
    }
#endif

    arcx_coord_destroy_diag fail_diag;
    memset(&fail_diag, 0, sizeof(fail_diag));

    if (shutdown_destroy_one(c, first_role, &fail_diag) != 0) {
        (void)arcx_coord_latch_quarantine_reason(
            c,
            ARCX_COORD_QREASON_PARTIAL_DESTROY_FAILED
        );
        if (arcx_coord_finish_finalize(c, 0) != ARCX_COORD_CTRL_OK) {
            return ARCX_COORD_STATUS_INTERNAL;
        }
        /* E-L-03: match repeat-call sticky mapping. */
        (void)fail_diag;
        return map_quarantined_status(c);
    }

    if (shutdown_destroy_one(c, second_role, &fail_diag) != 0) {
        (void)arcx_coord_latch_quarantine_reason(
            c,
            ARCX_COORD_QREASON_PARTIAL_DESTROY_FAILED
        );
        if (arcx_coord_finish_finalize(c, 0) != ARCX_COORD_CTRL_OK) {
            return ARCX_COORD_STATUS_INTERNAL;
        }
        (void)fail_diag;
        return map_quarantined_status(c);
    }

    if (arcx_coord_finish_finalize(c, 1) != ARCX_COORD_CTRL_OK) {
        return ARCX_COORD_STATUS_INTERNAL;
    }
    return ARCX_COORD_STATUS_OK;
}

static void coord_atomic_zero_cas_seq(arcx_plat_atomic_u32 *a) {
    uint32_t cur = arcx_plat_atomic_u32_load_seq(a);
    while (cur != 0u) {
        if (arcx_plat_atomic_u32_cas_seq(a, &cur, 0u) != 0) {
            return;
        }
    }
}

static int reset_init_mutex(
    struct arcx_backend_coordinator *c,
    arcx_coord_mutex_role role
) {
    arcx_plat_mutex *m =
        (role == ARCX_COORD_MUTEX_CACHE) ? &c->cache_mutex : &c->zip_gate_mutex;
    int rc = 0;
    arcx_os_error_domain dom = ARCX_OS_ERR_DOMAIN_NONE;
    int64_t code = 0;
    int injected = 0;

#if defined(ARCX_INTERNAL_TESTS)
    if (role == ARCX_COORD_MUTEX_CACHE) {
        arcx_coord_test_cnt_inc_internal(&c->test_cnt.cache_init_count);
    } else {
        arcx_coord_test_cnt_inc_internal(&c->test_cnt.zip_init_count);
    }
    injected = arcx_coord_maybe_mutex_fault_internal(
        role,
        ARCX_COORD_FAULT_PHASE_RESET_INIT,
        0u,
        &rc,
        &dom,
        &code
    );
#endif

    if (injected == 0) {
        rc = arcx_plat_mutex_init(m);
        if (rc != ARCX_PLAT_INIT_OK) {
            /* Snapshot TLS init diag immediately before any other platform call. */
            const arcx_plat_sync_diag *sync_diag = arcx_plat_sync_get_last_diag();
            arcx_plat_capture_os_error(&dom, &code);

            c->reset_diag.primary_init_error.mutex_role = role;
            c->reset_diag.primary_init_error.rc = (int32_t)rc;
            c->reset_diag.primary_init_error.domain = dom;
            c->reset_diag.primary_init_error.os_code =
                (code != 0)
                    ? code
                    : (int64_t)((sync_diag != NULL) ? sync_diag->primary_err : 0);
            c->reset_diag.primary_init_error.attr_cleanup_unconfirmed =
                (sync_diag != NULL) ? sync_diag->attr_cleanup_unconfirmed : 0u;

            if (sync_diag != NULL &&
                (sync_diag->secondary_attr_destroy_err != 0 ||
                 sync_diag->attr_cleanup_unconfirmed != 0u)) {
                c->reset_diag.secondary_init_error.mutex_role = role;
                c->reset_diag.secondary_init_error.rc = (int32_t)rc;
                c->reset_diag.secondary_init_error.domain = dom;
                c->reset_diag.secondary_init_error.os_code =
                    (int64_t)sync_diag->secondary_attr_destroy_err;
                c->reset_diag.secondary_init_error.attr_cleanup_unconfirmed =
                    sync_diag->attr_cleanup_unconfirmed;
            }
        }
    } else if (rc != ARCX_PLAT_INIT_OK) {
#if defined(ARCX_INTERNAL_TESTS)
        /* E-M-02: model Branch B live-rollback-failed initialized==1 on synthetic -2. */
        if (rc == ARCX_PLAT_INIT_ERR_LIVE_ROLLBACK_FAILED) {
            m->initialized = 1u;
        }
#endif
        c->reset_diag.primary_init_error.mutex_role = role;
        c->reset_diag.primary_init_error.rc = (int32_t)rc;
        c->reset_diag.primary_init_error.domain = dom;
        c->reset_diag.primary_init_error.os_code = code;
        c->reset_diag.primary_init_error.attr_cleanup_unconfirmed = 0u;
    }

    return rc;
}

static int reset_rollback_destroy_cache(struct arcx_backend_coordinator *c) {
    int rc = 0;
    arcx_os_error_domain dom = ARCX_OS_ERR_DOMAIN_NONE;
    int64_t code = 0;
    int injected = 0;

#if defined(ARCX_INTERNAL_TESTS)
    arcx_coord_test_cnt_inc_internal(&c->test_cnt.rollback_destroy_count);
    injected = arcx_coord_maybe_mutex_fault_internal(
        ARCX_COORD_MUTEX_CACHE,
        ARCX_COORD_FAULT_PHASE_RESET_ROLLBACK_DESTROY,
        0u,
        &rc,
        &dom,
        &code
    );
#endif

    if (injected == 0) {
        rc = arcx_plat_mutex_destroy(&c->cache_mutex);
        if (rc != 0) {
            /* Capture rollback destroy error directly; never read stale TLS init diag. */
            arcx_plat_capture_os_error(&dom, &code);
        }
    }

    if (rc == 0) {
        c->cache_life = ARCX_MUTEX_LIFE_DESTROYED;
        return 0;
    }

    /* Keep cache_mutex.initialized at its pre-call value on rollback failure. */
    c->cache_life = ARCX_MUTEX_LIFE_DESTROY_FAILED;
    c->reset_diag.rollback_destroy_error.mutex_role = ARCX_COORD_MUTEX_CACHE;
    c->reset_diag.rollback_destroy_error.rc = (int32_t)rc;
    c->reset_diag.rollback_destroy_error.domain = dom;
    c->reset_diag.rollback_destroy_error.os_code = code;
    c->reset_diag.rollback_destroy_error.attr_cleanup_unconfirmed = 0u;
    return -1;
}

static arcx_coord_ctrl_status reset_finish_quarantine(
    struct arcx_backend_coordinator *c
) {
    arcx_coord_ctrl_status qrc = arcx_coord_reset_commit_quarantine(
        c,
        ARCX_COORD_QREASON_RESET_REINIT_FAILED
    );
    if (qrc != ARCX_COORD_CTRL_OK) {
        return qrc;
    }
    return ARCX_COORD_CTRL_ERR_RESET_QUARANTINED;
}

static int in_flight_cap_overflows(uint32_t cap) {
    size_t max_cap = SIZE_MAX / sizeof(arcx_coord_in_flight_slot);
    return ((size_t)cap > max_cap) ? 1 : 0;
}

arcx_coord_ctrl_status arcx_coord_reset_after_external_join(
    struct arcx_backend_coordinator *c
) {
    /* Step 1: non-NULL coordinator pointer. */
    if (c == NULL) {
        return ARCX_COORD_CTRL_ERR_INVALID_ARG;
    }

    /* Step 2: exact coord_ctrl == (DESTROYED, 0). */
    arcx_coord_state st = ARCX_COORD_UNINIT;
    uint32_t commits = 0u;
    arcx_coord_ctrl_status s_rc = arcx_coord_get_ctrl_snapshot(c, &st, &commits);
    if (s_rc != ARCX_COORD_CTRL_OK) {
        return s_rc;
    }
    if (st == ARCX_COORD_POISONING || st == ARCX_COORD_POISONED) {
        return ARCX_COORD_CTRL_ERR_POISONED;
    }
    if (st == ARCX_COORD_QUARANTINED) {
        return ARCX_COORD_CTRL_ERR_QUARANTINED;
    }
    if (st != ARCX_COORD_DESTROYED || commits != 0u) {
        return ARCX_COORD_CTRL_ERR_NOT_ACTIVE;
    }

    /* Step 3: both mutexes must be uninitialized. */
    if (c->cache_mutex.initialized != 0u ||
        c->zip_gate_mutex.initialized != 0u) {
        return ARCX_COORD_CTRL_ERR_NOT_ACTIVE;
    }

    /* Step 4: in-flight slot table pointer/capacity consistency & no size overflow. */
    if ((c->in_flight_slots == NULL && c->in_flight_cap != 0u) ||
        in_flight_cap_overflows(c->in_flight_cap) != 0) {
        return ARCX_COORD_CTRL_ERR_NOT_ACTIVE;
    }

    /* Steps 1..4 all passed: clear reset_diag only (preserve rc_*_destroy until R1). */
    memset(&c->reset_diag, 0, sizeof(c->reset_diag));

    /* Re-init cache_mutex first. */
    int cache_rc = reset_init_mutex(c, ARCX_COORD_MUTEX_CACHE);
    if (cache_rc == ARCX_PLAT_INIT_ERR_CLEAN) {
        /* R2: clean failure; no zip init, no destroy, stay (DESTROYED, 0). */
        c->cache_life = ARCX_MUTEX_LIFE_DESTROYED;
        c->zip_gate_life = ARCX_MUTEX_LIFE_DESTROYED;
        return ARCX_COORD_CTRL_ERR_RESET_INIT_FAILED;
    }
    if (cache_rc != ARCX_PLAT_INIT_OK) {
        /* R3: live rollback failed; quarantine without zip init/retry/free. */
        c->cache_life = ARCX_MUTEX_LIFE_DESTROY_FAILED;
        c->zip_gate_life = ARCX_MUTEX_LIFE_DESTROYED;
        return reset_finish_quarantine(c);
    }

    /* Re-init zip_gate_mutex second. */
    int zip_rc = reset_init_mutex(c, ARCX_COORD_MUTEX_ZIP);
    if (zip_rc == ARCX_PLAT_INIT_ERR_CLEAN) {
        int rb_rc = reset_rollback_destroy_cache(c);
        c->zip_gate_life = ARCX_MUTEX_LIFE_DESTROYED;
        if (rb_rc == 0) {
            /* R4: zip clean fail + cache rollback OK -> stay (DESTROYED, 0). */
            return ARCX_COORD_CTRL_ERR_RESET_INIT_FAILED;
        }
        /* R5: zip clean fail + cache rollback fail -> QUARANTINED. */
        return reset_finish_quarantine(c);
    }
    if (zip_rc != ARCX_PLAT_INIT_OK) {
        /* R6 (Policy 1): zip live rollback fail + single rollback destroy on cache_mutex. */
        c->zip_gate_life = ARCX_MUTEX_LIFE_DESTROY_FAILED;
        (void)reset_rollback_destroy_cache(c);
        return reset_finish_quarantine(c);
    }

    /* R1: both re-initialized cleanly; reset domain state & commit (DESTROYED, 0) -> (UNINIT, 0). */
    coord_atomic_zero_cas_seq(&c->sf_budget_seq);
    coord_atomic_zero_cas_seq(&c->zip_gate_seq);
    coord_atomic_zero_cas_seq(&c->drain_seq);

    c->cache_life = ARCX_MUTEX_LIFE_LIVE;
    c->probe_epoch = 0u;
    c->active_probe_budget_bytes = 0u;
    c->in_flight_count = 0u;
    if (c->in_flight_cap > 0u) {
        memset(
            c->in_flight_slots,
            0,
            (size_t)c->in_flight_cap * sizeof(*c->in_flight_slots)
        );
    }

    c->zip_gate_life = ARCX_MUTEX_LIFE_LIVE;
    c->zip_gate_busy = 0u;
    c->zip_gate_waiters = 0u;

    memset(&c->rc_cache_destroy, 0, sizeof(c->rc_cache_destroy));
    memset(&c->rc_zip_destroy, 0, sizeof(c->rc_zip_destroy));
    memset(&c->reset_diag, 0, sizeof(c->reset_diag));

    arcx_coord_ctrl_status commit_rc = arcx_coord_reset_commit_uninit(c);
    if (commit_rc != ARCX_COORD_CTRL_OK) {
        return commit_rc;
    }

#if defined(ARCX_INTERNAL_TESTS)
    arcx_coord_test_cnt_inc_internal(&c->test_cnt.reset_count);
#endif
    return ARCX_COORD_CTRL_OK;
}
