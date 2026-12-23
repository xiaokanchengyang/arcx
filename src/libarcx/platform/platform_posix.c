#define _POSIX_C_SOURCE 200809L

#include "platform/platform.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <sched.h>
#include <time.h>
#include <unistd.h>
#if defined(__linux__)
#  include <sys/random.h>
#endif

static pthread_mutex_t g_arcx_once_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_arcx_clock_hook_mutex = PTHREAD_MUTEX_INITIALIZER;
static arcx_plat_monotonic_fn g_arcx_monotonic_hook = NULL;
static pthread_mutex_t g_arcx_rng_hook_mutex = PTHREAD_MUTEX_INITIALIZER;
static arcx_plat_random_fn g_arcx_random_hook = NULL;
#if !defined(__STDC_NO_ATOMICS__)
static atomic_int g_arcx_once_state = 0; /* 0 = uninit, 1 = ready, -1 = failed */
_Alignas(8) static _Atomic uint64_t g_arcx_next_thread_uid = 0u;
#else
static volatile int g_arcx_once_state = 0;
_Alignas(8) static volatile uint64_t g_arcx_next_thread_uid = 0u;
#endif

static ARCX_THREAD_LOCAL arcx_plat_sync_diag g_arcx_last_sync_diag = { 0, 0, 0u, { 0u, 0u, 0u } };
static ARCX_THREAD_LOCAL uint64_t g_arcx_thread_uid = 0u;

#if defined(ARCX_INTERNAL_TESTS)
static pthread_mutex_t g_arcx_sync_fault_mutex = PTHREAD_MUTEX_INITIALIZER;
static arcx_plat_sync_fault_fn g_arcx_sync_fault_hook = NULL;
static pthread_mutex_t g_arcx_sync_cnt_mutex = PTHREAD_MUTEX_INITIALIZER;
static uint32_t g_arcx_sync_call_counts[ARCX_PLAT_FAULT_OP_COUNT];

void arcx_plat_set_sync_fault_hook_for_test(arcx_plat_sync_fault_fn fn) {
    if (pthread_mutex_lock(&g_arcx_sync_fault_mutex) == 0) {
        g_arcx_sync_fault_hook = fn;
        (void)pthread_mutex_unlock(&g_arcx_sync_fault_mutex);
    }
}

void arcx_plat_reset_sync_test_counters_for_test(void) {
    if (pthread_mutex_lock(&g_arcx_sync_cnt_mutex) == 0) {
        memset(g_arcx_sync_call_counts, 0, sizeof(g_arcx_sync_call_counts));
        (void)pthread_mutex_unlock(&g_arcx_sync_cnt_mutex);
    }
}

void arcx_plat_get_sync_test_counters_for_test(arcx_plat_sync_test_counters *out) {
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof(*out));
    if (pthread_mutex_lock(&g_arcx_sync_cnt_mutex) == 0) {
        memcpy(out->calls, g_arcx_sync_call_counts, sizeof(out->calls));
        (void)pthread_mutex_unlock(&g_arcx_sync_cnt_mutex);
    }
}

static int arcx_plat_maybe_inject_fault(arcx_plat_sync_fault_op op, int *out_err) {
    uint32_t ordinal = 0u;
    arcx_plat_sync_fault_fn hook = NULL;

    if (pthread_mutex_lock(&g_arcx_sync_cnt_mutex) == 0) {
        ordinal = g_arcx_sync_call_counts[op];
        g_arcx_sync_call_counts[op] = ordinal + 1u;
        (void)pthread_mutex_unlock(&g_arcx_sync_cnt_mutex);
    }
    if (pthread_mutex_lock(&g_arcx_sync_fault_mutex) == 0) {
        hook = g_arcx_sync_fault_hook;
        (void)pthread_mutex_unlock(&g_arcx_sync_fault_mutex);
    }
    if (hook != NULL) {
        return hook(op, ordinal, out_err);
    }
    return 0;
}
#endif

static int arcx_norm_posix_err(int rc) {
    return (rc != 0) ? rc : EIO;
}

static void arcx_sync_diag_clear(void) {
    memset(&g_arcx_last_sync_diag, 0, sizeof(g_arcx_last_sync_diag));
}

const arcx_plat_sync_diag *arcx_plat_sync_get_last_diag(void) {
    return &g_arcx_last_sync_diag;
}

void arcx_plat_atomic_flag_init(arcx_plat_atomic_flag *flag, int32_t initial) {
    if (flag == NULL) {
        return;
    }
#if !defined(__STDC_NO_ATOMICS__)
    atomic_init(&flag->value, initial ? 1 : 0);
#else
    __atomic_store_n(&flag->value, initial ? 1 : 0, __ATOMIC_RELAXED);
#endif
}

void arcx_plat_atomic_flag_set_release(arcx_plat_atomic_flag *flag) {
    if (flag == NULL) {
        return;
    }
#if !defined(__STDC_NO_ATOMICS__)
    atomic_store_explicit(&flag->value, 1, memory_order_release);
#else
    __atomic_store_n(&flag->value, 1, __ATOMIC_RELEASE);
#endif
}

int32_t arcx_plat_atomic_flag_load_acquire(const arcx_plat_atomic_flag *flag) {
    if (flag == NULL) {
        return 0;
    }
#if !defined(__STDC_NO_ATOMICS__)
    return atomic_load_explicit(&flag->value, memory_order_acquire) != 0 ? 1 : 0;
#else
    return __atomic_load_n(&flag->value, __ATOMIC_ACQUIRE) != 0 ? 1 : 0;
#endif
}

void arcx_plat_atomic_flag_clear_seq(arcx_plat_atomic_flag *flag) {
    if (flag == NULL) {
        return;
    }
#if !defined(__STDC_NO_ATOMICS__)
    atomic_store_explicit(&flag->value, 0, memory_order_seq_cst);
#else
    __atomic_store_n(&flag->value, 0, __ATOMIC_SEQ_CST);
#endif
}

void arcx_plat_atomic_u32_init(arcx_plat_atomic_u32 *a, uint32_t initial) {
    if (a == NULL) {
        return;
    }
#if !defined(__STDC_NO_ATOMICS__)
    atomic_init(&a->raw, initial);
#else
    __atomic_store_n(&a->raw, initial, __ATOMIC_SEQ_CST);
#endif
}

uint32_t arcx_plat_atomic_u32_load_seq(arcx_plat_atomic_u32 *a) {
    if (a == NULL) {
        return 0u;
    }
#if !defined(__STDC_NO_ATOMICS__)
    return atomic_load_explicit(&a->raw, memory_order_seq_cst);
#else
    return __atomic_load_n(&a->raw, __ATOMIC_SEQ_CST);
#endif
}

int arcx_plat_atomic_u32_cas_seq(
    arcx_plat_atomic_u32 *a,
    uint32_t *expected,
    uint32_t desired
) {
    if (a == NULL || expected == NULL) {
        return 0;
    }
#if !defined(__STDC_NO_ATOMICS__)
    return atomic_compare_exchange_strong_explicit(
        &a->raw,
        expected,
        desired,
        memory_order_seq_cst,
        memory_order_seq_cst
    ) ? 1 : 0;
#else
    return __atomic_compare_exchange_n(
        &a->raw,
        expected,
        desired,
        0,
        __ATOMIC_SEQ_CST,
        __ATOMIC_SEQ_CST
    ) ? 1 : 0;
#endif
}

uint32_t arcx_plat_atomic_u32_inc_seq(arcx_plat_atomic_u32 *a) {
    if (a == NULL) {
        return 0u;
    }
#if !defined(__STDC_NO_ATOMICS__)
    uint32_t prev = atomic_fetch_add_explicit(&a->raw, UINT32_C(1), memory_order_seq_cst);
    return prev + UINT32_C(1);
#else
    return __atomic_add_fetch(&a->raw, UINT32_C(1), __ATOMIC_SEQ_CST);
#endif
}

uint64_t arcx_plat_current_thread_uid(void) {
    if (g_arcx_thread_uid != 0u) {
        return g_arcx_thread_uid;
    }
#if !defined(__STDC_NO_ATOMICS__)
    uint64_t prev = atomic_fetch_add_explicit(
        &g_arcx_next_thread_uid,
        UINT64_C(1),
        memory_order_seq_cst
    );
    g_arcx_thread_uid = prev + UINT64_C(1);
#else
    g_arcx_thread_uid = __atomic_add_fetch(
        &g_arcx_next_thread_uid,
        UINT64_C(1),
        __ATOMIC_SEQ_CST
    );
#endif
    return g_arcx_thread_uid;
}

int arcx_plat_mutex_init(arcx_plat_mutex *m) {
    arcx_sync_diag_clear();
    if (m == NULL) {
        g_arcx_last_sync_diag.primary_err = EINVAL;
        errno = EINVAL;
        return ARCX_PLAT_INIT_ERR_CLEAN;
    }
    if (m->initialized != 0u) {
        g_arcx_last_sync_diag.primary_err = EINVAL;
        errno = EINVAL;
        return ARCX_PLAT_INIT_ERR_LIVE_ROLLBACK_FAILED;
    }

    pthread_mutexattr_t attr;
    int rc = 0;
#if defined(ARCX_INTERNAL_TESTS)
    if (arcx_plat_maybe_inject_fault(ARCX_PLAT_FAULT_MUTEX_ATTR_INIT, &rc) == 0) {
        rc = pthread_mutexattr_init(&attr);
    }
#else
    rc = pthread_mutexattr_init(&attr);
#endif
    if (rc != 0) {
        /* Branch D: attr_init failed; attr_destroy called 0 times. */
        int saved = arcx_norm_posix_err(rc);
        g_arcx_last_sync_diag.primary_err = saved;
        g_arcx_last_sync_diag.secondary_attr_destroy_err = 0;
        g_arcx_last_sync_diag.attr_cleanup_unconfirmed = 0u;
        errno = saved;
        return ARCX_PLAT_INIT_ERR_CLEAN;
    }

#if defined(ARCX_INTERNAL_TESTS)
    if (arcx_plat_maybe_inject_fault(ARCX_PLAT_FAULT_MUTEX_ATTR_SETTYPE, &rc) == 0) {
        rc = pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_NORMAL);
    }
#else
    rc = pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_NORMAL);
#endif
    if (rc != 0) {
        int saved = arcx_norm_posix_err(rc);
        int rc_ad = 0;
#if defined(ARCX_INTERNAL_TESTS)
        if (arcx_plat_maybe_inject_fault(ARCX_PLAT_FAULT_MUTEX_ATTR_DESTROY, &rc_ad) == 0) {
            rc_ad = pthread_mutexattr_destroy(&attr);
        }
#else
        rc_ad = pthread_mutexattr_destroy(&attr);
#endif
        g_arcx_last_sync_diag.primary_err = saved;
        if (rc_ad != 0) {
            /* Branch C: double failure; attr_destroy called strictly once. */
            g_arcx_last_sync_diag.secondary_attr_destroy_err = arcx_norm_posix_err(rc_ad);
            g_arcx_last_sync_diag.attr_cleanup_unconfirmed = 1u;
        }
        /* Branch E when rc_ad == 0. */
        errno = saved;
        return ARCX_PLAT_INIT_ERR_CLEAN;
    }

#if defined(ARCX_INTERNAL_TESTS)
    if (arcx_plat_maybe_inject_fault(ARCX_PLAT_FAULT_MUTEX_INIT, &rc) == 0) {
        rc = pthread_mutex_init(&m->native, &attr);
    }
#else
    rc = pthread_mutex_init(&m->native, &attr);
#endif
    if (rc != 0) {
        int saved = arcx_norm_posix_err(rc);
        int rc_ad = 0;
#if defined(ARCX_INTERNAL_TESTS)
        if (arcx_plat_maybe_inject_fault(ARCX_PLAT_FAULT_MUTEX_ATTR_DESTROY, &rc_ad) == 0) {
            rc_ad = pthread_mutexattr_destroy(&attr);
        }
#else
        rc_ad = pthread_mutexattr_destroy(&attr);
#endif
        g_arcx_last_sync_diag.primary_err = saved;
        if (rc_ad != 0) {
            /* Branch C: double failure; attr_destroy called strictly once. */
            g_arcx_last_sync_diag.secondary_attr_destroy_err = arcx_norm_posix_err(rc_ad);
            g_arcx_last_sync_diag.attr_cleanup_unconfirmed = 1u;
        }
        /* Branch E when rc_ad == 0. */
        errno = saved;
        return ARCX_PLAT_INIT_ERR_CLEAN;
    }

    int rc_ad = 0;
#if defined(ARCX_INTERNAL_TESTS)
    if (arcx_plat_maybe_inject_fault(ARCX_PLAT_FAULT_MUTEX_ATTR_DESTROY, &rc_ad) == 0) {
        rc_ad = pthread_mutexattr_destroy(&attr);
    }
#else
    rc_ad = pthread_mutexattr_destroy(&attr);
#endif
    if (rc_ad != 0) {
        int saved_ad = arcx_norm_posix_err(rc_ad);
        int rc_del = 0;
#if defined(ARCX_INTERNAL_TESTS)
        if (arcx_plat_maybe_inject_fault(ARCX_PLAT_FAULT_MUTEX_DESTROY, &rc_del) == 0) {
            rc_del = pthread_mutex_destroy(&m->native);
        }
#else
        rc_del = pthread_mutex_destroy(&m->native);
#endif
        if (rc_del == 0) {
            /* Branch A: rollback succeeded -> initialized = 0, return -1. */
            m->initialized = 0u;
            g_arcx_last_sync_diag.primary_err = saved_ad;
            g_arcx_last_sync_diag.secondary_attr_destroy_err = saved_ad;
            g_arcx_last_sync_diag.attr_cleanup_unconfirmed = 1u;
            errno = saved_ad;
            return ARCX_PLAT_INIT_ERR_CLEAN;
        }
        /* Branch B: rollback failed -> keep initialized = 1, return -2. */
        int saved_del = arcx_norm_posix_err(rc_del);
        m->initialized = 1u;
        g_arcx_last_sync_diag.primary_err = saved_del;
        g_arcx_last_sync_diag.secondary_attr_destroy_err = saved_ad;
        g_arcx_last_sync_diag.attr_cleanup_unconfirmed = 1u;
        errno = saved_del;
        return ARCX_PLAT_INIT_ERR_LIVE_ROLLBACK_FAILED;
    }

    m->initialized = 1u;
    errno = 0;
    return ARCX_PLAT_INIT_OK;
}

int arcx_plat_mutex_destroy(arcx_plat_mutex *m) {
    if (m == NULL || m->initialized == 0u) {
        errno = EINVAL;
        return -1;
    }
    int rc = 0;
#if defined(ARCX_INTERNAL_TESTS)
    if (arcx_plat_maybe_inject_fault(ARCX_PLAT_FAULT_MUTEX_DESTROY, &rc) == 0) {
        rc = pthread_mutex_destroy(&m->native);
    }
#else
    rc = pthread_mutex_destroy(&m->native);
#endif
    if (rc != 0) {
        /* Leave m->initialized unchanged on destroy failure. */
        errno = arcx_norm_posix_err(rc);
        return -1;
    }
    m->initialized = 0u;
    errno = 0;
    return 0;
}

int arcx_plat_mutex_lock(arcx_plat_mutex *m) {
    if (m == NULL || m->initialized == 0u) {
        errno = EINVAL;
        return -1;
    }
    int rc = pthread_mutex_lock(&m->native);
    if (rc != 0) {
        errno = arcx_norm_posix_err(rc);
        return -1;
    }
    errno = 0;
    return 0;
}

arcx_plat_trylock_result arcx_plat_mutex_trylock(arcx_plat_mutex *m) {
    if (m == NULL || m->initialized == 0u) {
        errno = EINVAL;
        return ARCX_PLAT_TRYLOCK_ERROR;
    }
    int rc = 0;
#if defined(ARCX_INTERNAL_TESTS)
    if (arcx_plat_maybe_inject_fault(ARCX_PLAT_FAULT_MUTEX_TRYLOCK, &rc) == 0) {
        rc = pthread_mutex_trylock(&m->native);
    }
#else
    rc = pthread_mutex_trylock(&m->native);
#endif
    if (rc == 0) {
        errno = 0;
        return ARCX_PLAT_TRYLOCK_ACQUIRED;
    }
    if (rc == EBUSY) {
        errno = 0;
        return ARCX_PLAT_TRYLOCK_BUSY;
    }
    errno = arcx_norm_posix_err(rc);
    return ARCX_PLAT_TRYLOCK_ERROR;
}

int arcx_plat_mutex_unlock(arcx_plat_mutex *m) {
    if (m == NULL || m->initialized == 0u) {
        errno = EINVAL;
        return -1;
    }
    int rc = 0;
#if defined(ARCX_INTERNAL_TESTS)
    if (arcx_plat_maybe_inject_fault(ARCX_PLAT_FAULT_MUTEX_UNLOCK, &rc) == 0) {
        rc = pthread_mutex_unlock(&m->native);
    }
#else
    rc = pthread_mutex_unlock(&m->native);
#endif
    if (rc != 0) {
        /* Do NOT retry unlock. */
        errno = arcx_norm_posix_err(rc);
        return -1;
    }
    errno = 0;
    return 0;
}

int arcx_plat_cond_init(arcx_plat_cond *cond) {
    arcx_sync_diag_clear();
    if (cond == NULL) {
        g_arcx_last_sync_diag.primary_err = EINVAL;
        errno = EINVAL;
        return ARCX_PLAT_INIT_ERR_CLEAN;
    }
    if (cond->initialized != 0u) {
        g_arcx_last_sync_diag.primary_err = EINVAL;
        errno = EINVAL;
        return ARCX_PLAT_INIT_ERR_LIVE_ROLLBACK_FAILED;
    }

    pthread_condattr_t attr;
    int rc = 0;
#if defined(ARCX_INTERNAL_TESTS)
    if (arcx_plat_maybe_inject_fault(ARCX_PLAT_FAULT_COND_ATTR_INIT, &rc) == 0) {
        rc = pthread_condattr_init(&attr);
    }
#else
    rc = pthread_condattr_init(&attr);
#endif
    if (rc != 0) {
        int saved = arcx_norm_posix_err(rc);
        g_arcx_last_sync_diag.primary_err = saved;
        errno = saved;
        return ARCX_PLAT_INIT_ERR_CLEAN;
    }

#if !defined(__APPLE__)
#  if defined(ARCX_INTERNAL_TESTS)
    if (arcx_plat_maybe_inject_fault(ARCX_PLAT_FAULT_COND_ATTR_SETCLOCK, &rc) == 0) {
        rc = pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
    }
#  else
    rc = pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
#  endif
    if (rc != 0) {
        int saved = arcx_norm_posix_err(rc);
        int rc_ad = 0;
#  if defined(ARCX_INTERNAL_TESTS)
        if (arcx_plat_maybe_inject_fault(ARCX_PLAT_FAULT_COND_ATTR_DESTROY, &rc_ad) == 0) {
            rc_ad = pthread_condattr_destroy(&attr);
        }
#  else
        rc_ad = pthread_condattr_destroy(&attr);
#  endif
        g_arcx_last_sync_diag.primary_err = saved;
        if (rc_ad != 0) {
            g_arcx_last_sync_diag.secondary_attr_destroy_err = arcx_norm_posix_err(rc_ad);
            g_arcx_last_sync_diag.attr_cleanup_unconfirmed = 1u;
        }
        errno = saved;
        return ARCX_PLAT_INIT_ERR_CLEAN;
    }
#endif /* !defined(__APPLE__) (macOS deferred as OPEN-03) */

#if defined(ARCX_INTERNAL_TESTS)
    if (arcx_plat_maybe_inject_fault(ARCX_PLAT_FAULT_COND_INIT, &rc) == 0) {
        rc = pthread_cond_init(&cond->native, &attr);
    }
#else
    rc = pthread_cond_init(&cond->native, &attr);
#endif
    if (rc != 0) {
        int saved = arcx_norm_posix_err(rc);
        int rc_ad = 0;
#if defined(ARCX_INTERNAL_TESTS)
        if (arcx_plat_maybe_inject_fault(ARCX_PLAT_FAULT_COND_ATTR_DESTROY, &rc_ad) == 0) {
            rc_ad = pthread_condattr_destroy(&attr);
        }
#else
        rc_ad = pthread_condattr_destroy(&attr);
#endif
        g_arcx_last_sync_diag.primary_err = saved;
        if (rc_ad != 0) {
            g_arcx_last_sync_diag.secondary_attr_destroy_err = arcx_norm_posix_err(rc_ad);
            g_arcx_last_sync_diag.attr_cleanup_unconfirmed = 1u;
        }
        errno = saved;
        return ARCX_PLAT_INIT_ERR_CLEAN;
    }

    int rc_ad = 0;
#if defined(ARCX_INTERNAL_TESTS)
    if (arcx_plat_maybe_inject_fault(ARCX_PLAT_FAULT_COND_ATTR_DESTROY, &rc_ad) == 0) {
        rc_ad = pthread_condattr_destroy(&attr);
    }
#else
    rc_ad = pthread_condattr_destroy(&attr);
#endif
    if (rc_ad != 0) {
        int saved_ad = arcx_norm_posix_err(rc_ad);
        int rc_del = 0;
#if defined(ARCX_INTERNAL_TESTS)
        if (arcx_plat_maybe_inject_fault(ARCX_PLAT_FAULT_COND_DESTROY, &rc_del) == 0) {
            rc_del = pthread_cond_destroy(&cond->native);
        }
#else
        rc_del = pthread_cond_destroy(&cond->native);
#endif
        if (rc_del == 0) {
            cond->initialized = 0u;
            g_arcx_last_sync_diag.primary_err = saved_ad;
            g_arcx_last_sync_diag.secondary_attr_destroy_err = saved_ad;
            g_arcx_last_sync_diag.attr_cleanup_unconfirmed = 1u;
            errno = saved_ad;
            return ARCX_PLAT_INIT_ERR_CLEAN;
        }
        int saved_del = arcx_norm_posix_err(rc_del);
        cond->initialized = 1u;
        g_arcx_last_sync_diag.primary_err = saved_del;
        g_arcx_last_sync_diag.secondary_attr_destroy_err = saved_ad;
        g_arcx_last_sync_diag.attr_cleanup_unconfirmed = 1u;
        errno = saved_del;
        return ARCX_PLAT_INIT_ERR_LIVE_ROLLBACK_FAILED;
    }

    cond->initialized = 1u;
    errno = 0;
    return ARCX_PLAT_INIT_OK;
}

int arcx_plat_cond_destroy(arcx_plat_cond *cond) {
    if (cond == NULL || cond->initialized == 0u) {
        errno = EINVAL;
        return -1;
    }
    int rc = 0;
#if defined(ARCX_INTERNAL_TESTS)
    if (arcx_plat_maybe_inject_fault(ARCX_PLAT_FAULT_COND_DESTROY, &rc) == 0) {
        rc = pthread_cond_destroy(&cond->native);
    }
#else
    rc = pthread_cond_destroy(&cond->native);
#endif
    if (rc != 0) {
        /* Leave cond->initialized unchanged on destroy failure. */
        errno = arcx_norm_posix_err(rc);
        return -1;
    }
    cond->initialized = 0u;
    errno = 0;
    return 0;
}

int arcx_plat_cond_signal(arcx_plat_cond *cond) {
    if (cond == NULL || cond->initialized == 0u) {
        errno = EINVAL;
        return -1;
    }
    int rc = pthread_cond_signal(&cond->native);
    if (rc != 0) {
        errno = arcx_norm_posix_err(rc);
        return -1;
    }
    errno = 0;
    return 0;
}

int arcx_plat_cond_broadcast(arcx_plat_cond *cond) {
    if (cond == NULL || cond->initialized == 0u) {
        errno = EINVAL;
        return -1;
    }
    int rc = pthread_cond_broadcast(&cond->native);
    if (rc != 0) {
        errno = arcx_norm_posix_err(rc);
        return -1;
    }
    errno = 0;
    return 0;
}

arcx_plat_wait_result arcx_plat_cond_wait(arcx_plat_cond *cond, arcx_plat_mutex *m) {
    if (cond == NULL || cond->initialized == 0u || m == NULL || m->initialized == 0u) {
        errno = EINVAL;
        return ARCX_PLAT_WAIT_ERROR_PRECHECK;
    }
    int rc = 0;
#if defined(ARCX_INTERNAL_TESTS)
    if (arcx_plat_maybe_inject_fault(ARCX_PLAT_FAULT_COND_WAIT, &rc) == 0) {
        rc = pthread_cond_wait(&cond->native, &m->native);
    }
#else
    rc = pthread_cond_wait(&cond->native, &m->native);
#endif
    if (rc == 0) {
        errno = 0;
        return ARCX_PLAT_WAIT_SIGNALED;
    }
    errno = arcx_norm_posix_err(rc);
    return ARCX_PLAT_WAIT_ERROR_NATIVE;
}

arcx_plat_wait_result arcx_plat_cond_timedwait_ms(
    arcx_plat_cond *cond,
    arcx_plat_mutex *m,
    uint32_t timeout_ms
) {
    if (cond == NULL || cond->initialized == 0u ||
        m == NULL || m->initialized == 0u ||
        timeout_ms > ARCX_PLAT_WAIT_MAX_MS) {
        errno = EINVAL;
        return ARCX_PLAT_WAIT_ERROR_PRECHECK;
    }

#if defined(__APPLE__)
    /* OPEN-03 DEFERRED: macOS uses pthread_cond_timedwait_relative_np with monotonic retry. */
    struct timespec rel;
    rel.tv_sec = (time_t)(timeout_ms / UINT32_C(1000));
    rel.tv_nsec = (long)((timeout_ms % UINT32_C(1000)) * UINT32_C(1000000));
    int rc = pthread_cond_timedwait_relative_np(&cond->native, &m->native, &rel);
#else
    struct timespec deadline;
    errno = 0;
    if (clock_gettime(CLOCK_MONOTONIC, &deadline) != 0) {
        int saved = errno;
        errno = arcx_norm_posix_err(saved);
        return ARCX_PLAT_WAIT_ERROR_PRECHECK;
    }
    if (deadline.tv_sec < 0 || deadline.tv_nsec < 0 || deadline.tv_nsec >= 1000000000L) {
        errno = EIO;
        return ARCX_PLAT_WAIT_ERROR_PRECHECK;
    }
    uint64_t add_sec = (uint64_t)(timeout_ms / UINT32_C(1000));
    uint64_t add_nsec = (uint64_t)(timeout_ms % UINT32_C(1000)) * UINT64_C(1000000);
    uint64_t total_nsec = (uint64_t)deadline.tv_nsec + add_nsec;
    uint64_t carry_sec = total_nsec / UINT64_C(1000000000);
    uint64_t rem_nsec = total_nsec % UINT64_C(1000000000);
    uint64_t cur_sec = (uint64_t)deadline.tv_sec;
    /* Guard against time_t (32-bit or 64-bit, signed or unsigned) and uint64_t overflow. */
    size_t time_bits = sizeof(time_t) * (size_t)CHAR_BIT;
    size_t time_val_bits = (time_bits > 0u && (time_t)-1 < (time_t)0) ? (time_bits - 1u) : time_bits;
    uint64_t max_time_sec = UINT64_MAX;
    if (time_val_bits < 64u) {
        max_time_sec = UINT64_MAX >> (64u - time_val_bits);
    }
    if (add_sec > max_time_sec - carry_sec ||
        cur_sec > max_time_sec - (add_sec + carry_sec)) {
        errno = EOVERFLOW;
        return ARCX_PLAT_WAIT_ERROR_PRECHECK;
    }
    deadline.tv_sec = (time_t)(cur_sec + add_sec + carry_sec);
    deadline.tv_nsec = (long)rem_nsec;

    int rc = 0;
#  if defined(ARCX_INTERNAL_TESTS)
    if (arcx_plat_maybe_inject_fault(ARCX_PLAT_FAULT_COND_TIMEDWAIT, &rc) == 0) {
        rc = pthread_cond_timedwait(&cond->native, &m->native, &deadline);
    }
#  else
    rc = pthread_cond_timedwait(&cond->native, &m->native, &deadline);
#  endif
#endif

    if (rc == 0) {
        errno = 0;
        return ARCX_PLAT_WAIT_SIGNALED;
    }
    if (rc == ETIMEDOUT) {
        errno = 0;
        return ARCX_PLAT_WAIT_TIMEOUT;
    }
    errno = arcx_norm_posix_err(rc);
    return ARCX_PLAT_WAIT_ERROR_NATIVE;
}

void arcx_plat_thread_yield(void) {
    (void)sched_yield();
}

int arcx_plat_wait_slice_ms(uint32_t slice_ms) {
    if (slice_ms > ARCX_PLAT_WAIT_MAX_MS) {
        errno = EINVAL;
        return -1;
    }
    if (slice_ms == 0u) {
        int yrc = 0;
#if defined(ARCX_INTERNAL_TESTS)
        int inj_err = 0;
        if (arcx_plat_maybe_inject_fault(ARCX_PLAT_FAULT_SCHED_YIELD, &inj_err) != 0) {
            errno = arcx_norm_posix_err(inj_err);
            return -1;
        }
#endif
        yrc = sched_yield();
        if (yrc != 0) {
            int saved = errno;
            errno = arcx_norm_posix_err(saved);
            return -1;
        }
        errno = 0;
        return 0;
    }

#if defined(__APPLE__)
    /* OPEN-03 DEFERRED: macOS lacks clock_nanosleep. */
    struct timespec req;
    req.tv_sec = (time_t)(slice_ms / UINT32_C(1000));
    req.tv_nsec = (long)((slice_ms % UINT32_C(1000)) * UINT32_C(1000000));
    if (nanosleep(&req, NULL) != 0) {
        int saved = errno;
        if (saved == EINTR) {
            errno = 0;
            return 0;
        }
        errno = arcx_norm_posix_err(saved);
        return -1;
    }
    errno = 0;
    return 0;
#else
    struct timespec req;
    req.tv_sec = (time_t)(slice_ms / UINT32_C(1000));
    req.tv_nsec = (long)((slice_ms % UINT32_C(1000)) * UINT32_C(1000000));
    int rc = 0;
#  if defined(ARCX_INTERNAL_TESTS)
    if (arcx_plat_maybe_inject_fault(ARCX_PLAT_FAULT_WAIT_SLICE, &rc) == 0) {
        rc = clock_nanosleep(CLOCK_MONOTONIC, 0, &req, NULL);
    }
#  else
    rc = clock_nanosleep(CLOCK_MONOTONIC, 0, &req, NULL);
#  endif
    if (rc == 0 || rc == EINTR) {
        errno = 0;
        return 0;
    }
    errno = arcx_norm_posix_err(rc);
    return -1;
#endif
}

int arcx_plat_global_init_once(arcx_plat_init_fn init_fn) {
    if (init_fn == NULL) {
        return -1;
    }

#if !defined(__STDC_NO_ATOMICS__)
    if (atomic_load_explicit(&g_arcx_once_state, memory_order_acquire) == 1) {
        return 0;
    }
#else
    if (__atomic_load_n(&g_arcx_once_state, __ATOMIC_ACQUIRE) == 1) {
        return 0;
    }
#endif

    if (pthread_mutex_lock(&g_arcx_once_mutex) != 0) {
        return -1;
    }

#if !defined(__STDC_NO_ATOMICS__)
    if (atomic_load_explicit(&g_arcx_once_state, memory_order_relaxed) == 1) {
        pthread_mutex_unlock(&g_arcx_once_mutex);
        return 0;
    }
#else
    if (__atomic_load_n(&g_arcx_once_state, __ATOMIC_RELAXED) == 1) {
        pthread_mutex_unlock(&g_arcx_once_mutex);
        return 0;
    }
#endif

    int rc = init_fn();
    int next_state = (rc == 0) ? 1 : -1;

#if !defined(__STDC_NO_ATOMICS__)
    atomic_store_explicit(&g_arcx_once_state, next_state, memory_order_release);
#else
    __atomic_store_n(&g_arcx_once_state, next_state, __ATOMIC_RELEASE);
#endif

    pthread_mutex_unlock(&g_arcx_once_mutex);
    return (rc == 0) ? 0 : -1;
}

void arcx_plat_set_monotonic_hook_for_test(arcx_plat_monotonic_fn fn) {
    if (pthread_mutex_lock(&g_arcx_clock_hook_mutex) == 0) {
        g_arcx_monotonic_hook = fn;
        pthread_mutex_unlock(&g_arcx_clock_hook_mutex);
    }
}

/*
 * Returns monotonic nanoseconds (>= 1u) on success, or 0u on failure.
 * Native OS API failures (clock_gettime()) keep the POSIX error domain
 * (ARCX_OS_ERR_DOMAIN_POSIX_ERRNO, normalizing 0 to EIO). Non-API validation
 * and overflow failures set errno = EIO / EOVERFLOW. Note: Win32 deliberately
 * clears LastError to ERROR_SUCCESS (ARCX_OS_ERR_DOMAIN_NONE / 0) for non-API
 * validation/overflow failures instead of synthesizing fake Win32 error codes.
 */
uint64_t arcx_plat_monotonic_now_ns(void) {
    arcx_plat_monotonic_fn hook = NULL;
    if (pthread_mutex_lock(&g_arcx_clock_hook_mutex) == 0) {
        hook = g_arcx_monotonic_hook;
        pthread_mutex_unlock(&g_arcx_clock_hook_mutex);
    }
    /* Clear stale caller errno before executing test hook or clock_gettime(). */
    errno = 0;
    if (hook != NULL) {
        uint64_t hooked_ns = hook();
        if (hooked_ns != 0u) {
            errno = 0;
        }
        return hooked_ns;
    }

    struct timespec ts;
#if defined(ARCX_INTERNAL_TESTS)
    int inj_err = 0;
    if (arcx_plat_maybe_inject_fault(ARCX_PLAT_FAULT_CLOCK_GETTIME, &inj_err) != 0) {
        errno = arcx_norm_posix_err(inj_err);
        return 0u;
    }
    /* Reset errno in case fault-hook mutex/callback touched it. */
    errno = 0;
#endif
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        int saved = errno;
        errno = arcx_norm_posix_err(saved);
        return 0u;
    }
    if (ts.tv_sec < 0 || ts.tv_nsec < 0 || ts.tv_nsec >= 1000000000L) {
        errno = EIO;
        return 0u;
    }
    uint64_t sec = (uint64_t)ts.tv_sec;
    uint64_t nsec = (uint64_t)ts.tv_nsec;
    if (sec > (UINT64_MAX - nsec) / UINT64_C(1000000000)) {
        errno = EOVERFLOW;
        return 0u;
    }
    uint64_t total = (sec * UINT64_C(1000000000)) + nsec;
    errno = 0;
    return (total == 0u) ? 1u : total;
}

void arcx_plat_capture_os_error(arcx_os_error_domain *out_domain, int64_t *out_code) {
    int saved = errno;
    if (out_domain != NULL) {
        *out_domain = (saved != 0) ? ARCX_OS_ERR_DOMAIN_POSIX_ERRNO : ARCX_OS_ERR_DOMAIN_NONE;
    }
    if (out_code != NULL) {
        *out_code = (int64_t)saved;
    }
}

void arcx_plat_set_random_hook_for_test(arcx_plat_random_fn fn) {
    if (pthread_mutex_lock(&g_arcx_rng_hook_mutex) == 0) {
        g_arcx_random_hook = fn;
        pthread_mutex_unlock(&g_arcx_rng_hook_mutex);
    }
}

int arcx_plat_random_bytes(void *buf, size_t len) {
    if (buf == NULL && len > 0u) {
        return -1;
    }
    if (len == 0u) {
        return 0;
    }

    arcx_plat_random_fn hook = NULL;
    if (pthread_mutex_lock(&g_arcx_rng_hook_mutex) == 0) {
        hook = g_arcx_random_hook;
        pthread_mutex_unlock(&g_arcx_rng_hook_mutex);
    }
    if (hook != NULL) {
        return hook(buf, len);
    }

    uint8_t *out = (uint8_t *)buf;
    size_t off = 0u;

#if defined(__linux__)
    int use_dev_urandom = 0;
    while (off < len) {
        ssize_t n = getrandom(out + off, len - off, 0u);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            if (errno == ENOSYS) {
                use_dev_urandom = 1;
                break;
            }
            return -1;
        }
        if (n == 0) {
            return -1;
        }
        off += (size_t)n;
    }
    if (!use_dev_urandom) {
        return (off == len) ? 0 : -1;
    }
#endif

    int fd = -1;
    do {
        fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    } while (fd < 0 && errno == EINTR);
    if (fd < 0) {
        return -1;
    }

    while (off < len) {
        ssize_t n = read(fd, out + off, len - off);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            (void)close(fd);
            return -1;
        }
        if (n == 0) {
            (void)close(fd);
            return -1;
        }
        off += (size_t)n;
    }

    if (close(fd) != 0) {
        return -1;
    }
    return 0;
}
