#define _POSIX_C_SOURCE 200809L

#include "platform/platform.h"

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#  include <process.h>
#  define ARCX_TEST_WIN32 1
#else
#  include <pthread.h>
#  include <signal.h>
#  include <unistd.h>
#  define ARCX_TEST_WIN32 0
#endif

static arcx_plat_atomic_u32 g_failures;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, #cond);    \
            (void)arcx_plat_atomic_u32_inc_seq(&g_failures);                     \
        }                                                                        \
    } while (0)

/* ---- Deterministic monotonic clock test hooks ---- */
static uint64_t g_clock_hook_ret = 0u;
static int g_clock_hook_set_err = 0;
static int g_clock_hook_err_val = 0;

static uint64_t clock_hook_cb(void) {
    if (g_clock_hook_set_err) {
#if ARCX_TEST_WIN32
        SetLastError((DWORD)g_clock_hook_err_val);
#else
        errno = g_clock_hook_err_val;
#endif
    }
    return g_clock_hook_ret;
}

/* ---- Deterministic fault-injection state ---- */
typedef struct fault_plan {
    int enabled[ARCX_PLAT_FAULT_OP_COUNT];
    int err[ARCX_PLAT_FAULT_OP_COUNT];
} fault_plan;

static fault_plan g_plan;

static void fault_reset(void) {
    memset(&g_plan, 0, sizeof(g_plan));
    arcx_plat_set_sync_fault_hook_for_test(NULL);
    arcx_plat_reset_sync_test_counters_for_test();
}

static int fault_cb(arcx_plat_sync_fault_op op, uint32_t ordinal, int *out_err) {
    (void)ordinal;
    if (op >= 0 && op < ARCX_PLAT_FAULT_OP_COUNT && g_plan.enabled[op]) {
        *out_err = g_plan.err[op];
        return 1;
    }
    return 0;
}

static void fault_enable(arcx_plat_sync_fault_op op, int err) {
    g_plan.enabled[op] = 1;
    g_plan.err[op] = err;
    arcx_plat_set_sync_fault_hook_for_test(fault_cb);
}

static void assert_diag_zero(void) {
    const arcx_plat_sync_diag *d = arcx_plat_sync_get_last_diag();
    CHECK(d != NULL);
    CHECK(d->primary_err == 0);
    CHECK(d->secondary_attr_destroy_err == 0);
    CHECK(d->attr_cleanup_unconfirmed == 0u);
}

static void reset_stale_err(void) {
#if ARCX_TEST_WIN32
    SetLastError(ERROR_ACCESS_DENIED);
#else
    errno = EPERM;
#endif
}

static void check_invalid_param_err(void) {
#if ARCX_TEST_WIN32
    CHECK(GetLastError() == ERROR_INVALID_PARAMETER);
#else
    CHECK(errno == EINVAL);
#endif
}

/* ---- 1. Atomic u32 & flag tests ---- */
static void test_atomics_and_flags(void) {
    arcx_plat_atomic_flag flag;
    const arcx_plat_atomic_flag *cflag = &flag;
    arcx_plat_atomic_flag_init(&flag, 0);
    CHECK(arcx_plat_atomic_flag_load_acquire(cflag) == 0);
    arcx_plat_atomic_flag_set_release(&flag);
    CHECK(arcx_plat_atomic_flag_load_acquire(cflag) == 1);
    arcx_plat_atomic_flag_clear_seq(&flag);
    CHECK(arcx_plat_atomic_flag_load_acquire(cflag) == 0);

    arcx_plat_atomic_u32 a;
    arcx_plat_atomic_u32_init(&a, 0u);
    CHECK(arcx_plat_atomic_u32_load_seq(&a) == 0u);

    /* Bit-31 patterns representing states 4..7 */
    const uint32_t patterns[4] = {
        UINT32_C(0x80000000),
        UINT32_C(0xA0000000),
        UINT32_C(0xC0000000),
        UINT32_C(0xE0000000)
    };
    uint32_t cur = 0u;
    for (size_t i = 0; i < 4u; i++) {
        uint32_t exp = cur;
        CHECK(arcx_plat_atomic_u32_cas_seq(&a, &exp, patterns[i]) == 1);
        CHECK(arcx_plat_atomic_u32_load_seq(&a) == patterns[i]);
        cur = patterns[i];
    }

    /* Failed strong CAS writes actual previous value into *expected */
    uint32_t wrong_exp = UINT32_C(0x12345678);
    CHECK(arcx_plat_atomic_u32_cas_seq(&a, &wrong_exp, 1u) == 0);
    CHECK(wrong_exp == patterns[3]);
    CHECK(arcx_plat_atomic_u32_load_seq(&a) == patterns[3]);

    /* inc_seq returns NEW value and wraps UINT32_MAX -> 0 -> 1 cleanly */
    arcx_plat_atomic_u32_init(&a, UINT32_MAX - 1u);
    CHECK(arcx_plat_atomic_u32_inc_seq(&a) == UINT32_MAX);
    CHECK(arcx_plat_atomic_u32_inc_seq(&a) == 0u);
    CHECK(arcx_plat_atomic_u32_inc_seq(&a) == 1u);
    CHECK(arcx_plat_atomic_u32_load_seq(&a) == 1u);
}

/* ---- 2. Mutex & Cond lifecycle, prechecks, errno/LastError isolation ---- */
static void test_mutex_cond_basics(void) {
    fault_reset();

    /* NULL prechecks */
#if !ARCX_TEST_WIN32
    errno = EPERM;
    CHECK(arcx_plat_mutex_init(NULL) == ARCX_PLAT_INIT_ERR_CLEAN);
    CHECK(errno == EINVAL);
    CHECK(arcx_plat_sync_get_last_diag()->primary_err == EINVAL);
    CHECK(arcx_plat_sync_get_last_diag()->secondary_attr_destroy_err == 0);
    CHECK(arcx_plat_sync_get_last_diag()->attr_cleanup_unconfirmed == 0u);

    errno = EPERM;
    CHECK(arcx_plat_cond_init(NULL) == ARCX_PLAT_INIT_ERR_CLEAN);
    CHECK(errno == EINVAL);
    CHECK(arcx_plat_sync_get_last_diag()->primary_err == EINVAL);

    errno = EPERM;
    CHECK(arcx_plat_mutex_destroy(NULL) == -1 && errno == EINVAL);
    CHECK(arcx_plat_mutex_lock(NULL) == -1 && errno == EINVAL);
    CHECK(arcx_plat_mutex_trylock(NULL) == ARCX_PLAT_TRYLOCK_ERROR && errno == EINVAL);
    CHECK(arcx_plat_mutex_unlock(NULL) == -1 && errno == EINVAL);
    CHECK(arcx_plat_cond_destroy(NULL) == -1 && errno == EINVAL);
    CHECK(arcx_plat_cond_signal(NULL) == -1 && errno == EINVAL);
    CHECK(arcx_plat_cond_broadcast(NULL) == -1 && errno == EINVAL);
    CHECK(arcx_plat_cond_wait(NULL, NULL) == ARCX_PLAT_WAIT_ERROR_PRECHECK && errno == EINVAL);
    CHECK(arcx_plat_cond_timedwait_ms(NULL, NULL, 1u) == ARCX_PLAT_WAIT_ERROR_PRECHECK && errno == EINVAL);
#else
    SetLastError(ERROR_ACCESS_DENIED);
    CHECK(arcx_plat_mutex_init(NULL) == ARCX_PLAT_INIT_ERR_CLEAN);
    CHECK(GetLastError() == ERROR_INVALID_PARAMETER);
    CHECK(arcx_plat_sync_get_last_diag()->primary_err == (int32_t)ERROR_INVALID_PARAMETER);
    CHECK(arcx_plat_sync_get_last_diag()->secondary_attr_destroy_err == 0);
    CHECK(arcx_plat_sync_get_last_diag()->attr_cleanup_unconfirmed == 0u);

    SetLastError(ERROR_ACCESS_DENIED);
    CHECK(arcx_plat_cond_init(NULL) == ARCX_PLAT_INIT_ERR_CLEAN);
    CHECK(GetLastError() == ERROR_INVALID_PARAMETER);
    CHECK(arcx_plat_sync_get_last_diag()->primary_err == (int32_t)ERROR_INVALID_PARAMETER);

    SetLastError(ERROR_ACCESS_DENIED);
    CHECK(arcx_plat_mutex_destroy(NULL) == -1 && GetLastError() == ERROR_INVALID_PARAMETER);
    SetLastError(ERROR_ACCESS_DENIED);
    CHECK(arcx_plat_mutex_lock(NULL) == -1 && GetLastError() == ERROR_INVALID_PARAMETER);
    SetLastError(ERROR_ACCESS_DENIED);
    CHECK(arcx_plat_mutex_trylock(NULL) == ARCX_PLAT_TRYLOCK_ERROR &&
          GetLastError() == ERROR_INVALID_PARAMETER);
    SetLastError(ERROR_ACCESS_DENIED);
    CHECK(arcx_plat_mutex_unlock(NULL) == -1 && GetLastError() == ERROR_INVALID_PARAMETER);
    SetLastError(ERROR_ACCESS_DENIED);
    CHECK(arcx_plat_cond_destroy(NULL) == -1 && GetLastError() == ERROR_INVALID_PARAMETER);
    SetLastError(ERROR_ACCESS_DENIED);
    CHECK(arcx_plat_cond_signal(NULL) == -1 && GetLastError() == ERROR_INVALID_PARAMETER);
    SetLastError(ERROR_ACCESS_DENIED);
    CHECK(arcx_plat_cond_broadcast(NULL) == -1 && GetLastError() == ERROR_INVALID_PARAMETER);
    SetLastError(ERROR_ACCESS_DENIED);
    CHECK(arcx_plat_cond_wait(NULL, NULL) == ARCX_PLAT_WAIT_ERROR_PRECHECK &&
          GetLastError() == ERROR_INVALID_PARAMETER);
    SetLastError(ERROR_ACCESS_DENIED);
    CHECK(arcx_plat_cond_timedwait_ms(NULL, NULL, 1u) == ARCX_PLAT_WAIT_ERROR_PRECHECK &&
          GetLastError() == ERROR_INVALID_PARAMETER);
#endif

    /* Uninitialized object operations */
    arcx_plat_mutex m;
    arcx_plat_cond c;
    memset(&m, 0, sizeof(m));
    memset(&c, 0, sizeof(c));
    reset_stale_err();
    CHECK(arcx_plat_mutex_destroy(&m) == -1);
    check_invalid_param_err();
    reset_stale_err();
    CHECK(arcx_plat_mutex_lock(&m) == -1);
    check_invalid_param_err();
    reset_stale_err();
    CHECK(arcx_plat_mutex_trylock(&m) == ARCX_PLAT_TRYLOCK_ERROR);
    check_invalid_param_err();
    reset_stale_err();
    CHECK(arcx_plat_mutex_unlock(&m) == -1);
    check_invalid_param_err();
    reset_stale_err();
    CHECK(arcx_plat_cond_destroy(&c) == -1);
    check_invalid_param_err();
    reset_stale_err();
    CHECK(arcx_plat_cond_signal(&c) == -1);
    check_invalid_param_err();
    reset_stale_err();
    CHECK(arcx_plat_cond_broadcast(&c) == -1);
    check_invalid_param_err();
    reset_stale_err();
    CHECK(arcx_plat_cond_wait(&c, &m) == ARCX_PLAT_WAIT_ERROR_PRECHECK);
    check_invalid_param_err();
    reset_stale_err();
    CHECK(arcx_plat_cond_timedwait_ms(&c, &m, 1u) == ARCX_PLAT_WAIT_ERROR_PRECHECK);
    check_invalid_param_err();

    /* Normal init clears diag; duplicate init returns -2 keeping initialized==1 */
#if !ARCX_TEST_WIN32
    errno = EAGAIN;
#endif
    CHECK(arcx_plat_mutex_init(&m) == ARCX_PLAT_INIT_OK);
    CHECK(m.initialized == 1u);
    assert_diag_zero();
#if !ARCX_TEST_WIN32
    CHECK(errno == 0);
    errno = EAGAIN;
#endif
    CHECK(arcx_plat_mutex_init(&m) == ARCX_PLAT_INIT_ERR_LIVE_ROLLBACK_FAILED);
    CHECK(m.initialized == 1u);
#if !ARCX_TEST_WIN32
    CHECK(errno == EINVAL);
    CHECK(arcx_plat_sync_get_last_diag()->primary_err == EINVAL);
#else
    CHECK(GetLastError() == ERROR_INVALID_PARAMETER);
    CHECK(arcx_plat_sync_get_last_diag()->primary_err == (int32_t)ERROR_INVALID_PARAMETER);
#endif
    CHECK(arcx_plat_sync_get_last_diag()->secondary_attr_destroy_err == 0);
    CHECK(arcx_plat_sync_get_last_diag()->attr_cleanup_unconfirmed == 0u);

    /* Same-thread NORMAL trylock re-entry returns BUSY (zero deadlock), errno=0 */
#if !ARCX_TEST_WIN32
    errno = EPERM;
#endif
    CHECK(arcx_plat_mutex_trylock(&m) == ARCX_PLAT_TRYLOCK_ACQUIRED);
#if !ARCX_TEST_WIN32
    CHECK(errno == 0);
    errno = EPERM;
#endif
    CHECK(arcx_plat_mutex_trylock(&m) == ARCX_PLAT_TRYLOCK_BUSY);
#if !ARCX_TEST_WIN32
    CHECK(errno == 0);
#endif
    CHECK(arcx_plat_mutex_unlock(&m) == 0);
#if !ARCX_TEST_WIN32
    CHECK(errno == 0);
#endif

    /* Mock destroy EBUSY keeps initialized == 1 */
    fault_reset();
#if !ARCX_TEST_WIN32
    fault_enable(ARCX_PLAT_FAULT_MUTEX_DESTROY, EBUSY);
    errno = EPERM;
    CHECK(arcx_plat_mutex_destroy(&m) == -1);
    CHECK(errno == EBUSY);
    CHECK(m.initialized == 1u);
#else
    fault_enable(ARCX_PLAT_FAULT_MUTEX_DESTROY, (int)ERROR_BUSY);
    CHECK(arcx_plat_mutex_destroy(&m) == -1);
    CHECK(GetLastError() == ERROR_BUSY);
    CHECK(m.initialized == 1u);
#endif
    fault_reset();

    /* Normal destroy & re-init */
    CHECK(arcx_plat_mutex_destroy(&m) == 0);
    CHECK(m.initialized == 0u);
    CHECK(arcx_plat_mutex_destroy(&m) == -1);
    CHECK(arcx_plat_mutex_init(&m) == ARCX_PLAT_INIT_OK);
    CHECK(arcx_plat_cond_init(&c) == ARCX_PLAT_INIT_OK);
    assert_diag_zero();
    CHECK(arcx_plat_cond_init(&c) == ARCX_PLAT_INIT_ERR_LIVE_ROLLBACK_FAILED);
    CHECK(c.initialized == 1u);
    CHECK(arcx_plat_cond_signal(&c) == 0);
    CHECK(arcx_plat_cond_broadcast(&c) == 0);

    /* timedwait_ms invalid bounds (>60000 & UINT32_MAX) return PRECHECK */
    CHECK(arcx_plat_mutex_lock(&m) == 0);
    CHECK(arcx_plat_cond_timedwait_ms(&c, &m, 60001u) == ARCX_PLAT_WAIT_ERROR_PRECHECK);
    CHECK(arcx_plat_cond_timedwait_ms(&c, &m, UINT32_MAX) == ARCX_PLAT_WAIT_ERROR_PRECHECK);
#if !ARCX_TEST_WIN32
    CHECK(errno == EINVAL);
#endif
    CHECK(arcx_plat_cond_timedwait_ms(&c, &m, 0u) == ARCX_PLAT_WAIT_TIMEOUT);
    CHECK(arcx_plat_cond_timedwait_ms(&c, &m, 10u) == ARCX_PLAT_WAIT_TIMEOUT);
    CHECK(arcx_plat_mutex_unlock(&m) == 0);

    CHECK(arcx_plat_cond_destroy(&c) == 0);
    CHECK(arcx_plat_mutex_destroy(&m) == 0);
}

/* ---- 3. T-SYNC-14: POSIX Branches A-E, trylock/unlock/wait faults ---- */
#if !ARCX_TEST_WIN32
static void test_posix_branches_a_to_e(void) {
    arcx_plat_sync_test_counters cnt;
    arcx_plat_mutex m;
    arcx_plat_cond c;
    memset(&m, 0, sizeof(m));
    memset(&c, 0, sizeof(c));

    /* Mutex Branch D: attr_init fails -> attr_destroy count == 0 */
    fault_reset();
    fault_enable(ARCX_PLAT_FAULT_MUTEX_ATTR_INIT, ENOMEM);
    errno = EPERM;
    CHECK(arcx_plat_mutex_init(&m) == ARCX_PLAT_INIT_ERR_CLEAN);
    CHECK(errno == ENOMEM);
    CHECK(m.initialized == 0u);
    CHECK(arcx_plat_sync_get_last_diag()->primary_err == ENOMEM);
    CHECK(arcx_plat_sync_get_last_diag()->secondary_attr_destroy_err == 0);
    CHECK(arcx_plat_sync_get_last_diag()->attr_cleanup_unconfirmed == 0u);
    arcx_plat_get_sync_test_counters_for_test(&cnt);
    CHECK(cnt.calls[ARCX_PLAT_FAULT_MUTEX_ATTR_DESTROY] == 0u);

    /* Mutex Branch E: settype fails, attr_destroy succeeds (called once) */
    fault_reset();
    fault_enable(ARCX_PLAT_FAULT_MUTEX_ATTR_SETTYPE, EINVAL);
    errno = EPERM;
    CHECK(arcx_plat_mutex_init(&m) == ARCX_PLAT_INIT_ERR_CLEAN);
    CHECK(errno == EINVAL);
    CHECK(m.initialized == 0u);
    CHECK(arcx_plat_sync_get_last_diag()->primary_err == EINVAL);
    CHECK(arcx_plat_sync_get_last_diag()->secondary_attr_destroy_err == 0);
    CHECK(arcx_plat_sync_get_last_diag()->attr_cleanup_unconfirmed == 0u);
    arcx_plat_get_sync_test_counters_for_test(&cnt);
    CHECK(cnt.calls[ARCX_PLAT_FAULT_MUTEX_ATTR_DESTROY] == 1u);
    CHECK(cnt.calls[ARCX_PLAT_FAULT_MUTEX_DESTROY] == 0u);

    /* Mutex Branch C: mutex_init fails AND attr_destroy fails (double failure) */
    fault_reset();
    fault_enable(ARCX_PLAT_FAULT_MUTEX_INIT, ENOMEM);
    fault_enable(ARCX_PLAT_FAULT_MUTEX_ATTR_DESTROY, EIO);
    errno = EPERM;
    CHECK(arcx_plat_mutex_init(&m) == ARCX_PLAT_INIT_ERR_CLEAN);
    CHECK(errno == ENOMEM);
    CHECK(m.initialized == 0u);
    CHECK(arcx_plat_sync_get_last_diag()->primary_err == ENOMEM);
    CHECK(arcx_plat_sync_get_last_diag()->secondary_attr_destroy_err == EIO);
    CHECK(arcx_plat_sync_get_last_diag()->attr_cleanup_unconfirmed == 1u);
    arcx_plat_get_sync_test_counters_for_test(&cnt);
    CHECK(cnt.calls[ARCX_PLAT_FAULT_MUTEX_ATTR_DESTROY] == 1u);
    CHECK(cnt.calls[ARCX_PLAT_FAULT_MUTEX_DESTROY] == 0u);

    /* Mutex Branch A: mutex_init OK, attr_destroy fails, rollback destroy OK */
    fault_reset();
    fault_enable(ARCX_PLAT_FAULT_MUTEX_ATTR_DESTROY, EIO);
    errno = EPERM;
    CHECK(arcx_plat_mutex_init(&m) == ARCX_PLAT_INIT_ERR_CLEAN);
    CHECK(errno == EIO);
    CHECK(m.initialized == 0u);
    CHECK(arcx_plat_sync_get_last_diag()->primary_err == EIO);
    CHECK(arcx_plat_sync_get_last_diag()->secondary_attr_destroy_err == EIO);
    CHECK(arcx_plat_sync_get_last_diag()->attr_cleanup_unconfirmed == 1u);
    arcx_plat_get_sync_test_counters_for_test(&cnt);
    CHECK(cnt.calls[ARCX_PLAT_FAULT_MUTEX_ATTR_DESTROY] == 1u);
    CHECK(cnt.calls[ARCX_PLAT_FAULT_MUTEX_DESTROY] == 1u);

    /* Mutex Branch B: mutex_init OK, attr_destroy fails, rollback destroy fails (EBUSY) */
    fault_reset();
    fault_enable(ARCX_PLAT_FAULT_MUTEX_ATTR_DESTROY, EIO);
    fault_enable(ARCX_PLAT_FAULT_MUTEX_DESTROY, EBUSY);
    errno = EPERM;
    CHECK(arcx_plat_mutex_init(&m) == ARCX_PLAT_INIT_ERR_LIVE_ROLLBACK_FAILED);
    CHECK(errno == EBUSY);
    CHECK(m.initialized == 1u);
    CHECK(arcx_plat_sync_get_last_diag()->primary_err == EBUSY);
    CHECK(arcx_plat_sync_get_last_diag()->secondary_attr_destroy_err == EIO);
    CHECK(arcx_plat_sync_get_last_diag()->attr_cleanup_unconfirmed == 1u);
    arcx_plat_get_sync_test_counters_for_test(&cnt);
    CHECK(cnt.calls[ARCX_PLAT_FAULT_MUTEX_ATTR_DESTROY] == 1u);
    CHECK(cnt.calls[ARCX_PLAT_FAULT_MUTEX_DESTROY] == 1u);

    /* Clear fault hook and cleanly destroy the live mutex from Branch B */
    fault_reset();
    CHECK(arcx_plat_mutex_destroy(&m) == 0);
    CHECK(m.initialized == 0u);

    /* Subsequent healthy init must clear diag to all-zero */
    CHECK(arcx_plat_mutex_init(&m) == ARCX_PLAT_INIT_OK);
    assert_diag_zero();

    /* Injected trylock error & unlock error (no unlock retry!) */
    fault_reset();
    fault_enable(ARCX_PLAT_FAULT_MUTEX_TRYLOCK, EAGAIN);
    errno = EPERM;
    CHECK(arcx_plat_mutex_trylock(&m) == ARCX_PLAT_TRYLOCK_ERROR);
    CHECK(errno == EAGAIN);
    fault_reset();

    fault_enable(ARCX_PLAT_FAULT_MUTEX_UNLOCK, EPERM);
    errno = EAGAIN;
    CHECK(arcx_plat_mutex_unlock(&m) == -1);
    CHECK(errno == EPERM);
    arcx_plat_get_sync_test_counters_for_test(&cnt);
    CHECK(cnt.calls[ARCX_PLAT_FAULT_MUTEX_UNLOCK] == 1u);
    fault_reset();

    /* Cond Branch D */
    fault_enable(ARCX_PLAT_FAULT_COND_ATTR_INIT, ENOMEM);
    errno = EPERM;
    CHECK(arcx_plat_cond_init(&c) == ARCX_PLAT_INIT_ERR_CLEAN);
    CHECK(errno == ENOMEM);
    CHECK(c.initialized == 0u);
    arcx_plat_get_sync_test_counters_for_test(&cnt);
    CHECK(cnt.calls[ARCX_PLAT_FAULT_COND_ATTR_DESTROY] == 0u);

    /* Cond Branch E (setclock failure — must NOT fall back to CLOCK_REALTIME) */
    fault_reset();
    fault_enable(ARCX_PLAT_FAULT_COND_ATTR_SETCLOCK, EINVAL);
    errno = EPERM;
    CHECK(arcx_plat_cond_init(&c) == ARCX_PLAT_INIT_ERR_CLEAN);
    CHECK(errno == EINVAL);
    CHECK(c.initialized == 0u);
    CHECK(arcx_plat_sync_get_last_diag()->primary_err == EINVAL);
    CHECK(arcx_plat_sync_get_last_diag()->secondary_attr_destroy_err == 0);
    CHECK(arcx_plat_sync_get_last_diag()->attr_cleanup_unconfirmed == 0u);
    arcx_plat_get_sync_test_counters_for_test(&cnt);
    CHECK(cnt.calls[ARCX_PLAT_FAULT_COND_ATTR_DESTROY] == 1u);

    /* Cond Branch C */
    fault_reset();
    fault_enable(ARCX_PLAT_FAULT_COND_INIT, ENOMEM);
    fault_enable(ARCX_PLAT_FAULT_COND_ATTR_DESTROY, EIO);
    CHECK(arcx_plat_cond_init(&c) == ARCX_PLAT_INIT_ERR_CLEAN);
    CHECK(errno == ENOMEM);
    CHECK(c.initialized == 0u);
    CHECK(arcx_plat_sync_get_last_diag()->primary_err == ENOMEM);
    CHECK(arcx_plat_sync_get_last_diag()->secondary_attr_destroy_err == EIO);
    CHECK(arcx_plat_sync_get_last_diag()->attr_cleanup_unconfirmed == 1u);

    /* Cond Branch A */
    fault_reset();
    fault_enable(ARCX_PLAT_FAULT_COND_ATTR_DESTROY, EIO);
    CHECK(arcx_plat_cond_init(&c) == ARCX_PLAT_INIT_ERR_CLEAN);
    CHECK(errno == EIO);
    CHECK(c.initialized == 0u);
    CHECK(arcx_plat_sync_get_last_diag()->primary_err == EIO);
    CHECK(arcx_plat_sync_get_last_diag()->attr_cleanup_unconfirmed == 1u);

    /* Cond Branch B */
    fault_reset();
    fault_enable(ARCX_PLAT_FAULT_COND_ATTR_DESTROY, EIO);
    fault_enable(ARCX_PLAT_FAULT_COND_DESTROY, EBUSY);
    CHECK(arcx_plat_cond_init(&c) == ARCX_PLAT_INIT_ERR_LIVE_ROLLBACK_FAILED);
    CHECK(errno == EBUSY);
    CHECK(c.initialized == 1u);
    CHECK(arcx_plat_sync_get_last_diag()->primary_err == EBUSY);
    CHECK(arcx_plat_sync_get_last_diag()->secondary_attr_destroy_err == EIO);
    CHECK(arcx_plat_sync_get_last_diag()->attr_cleanup_unconfirmed == 1u);

    fault_reset();
    CHECK(arcx_plat_cond_destroy(&c) == 0);
    CHECK(arcx_plat_cond_init(&c) == ARCX_PLAT_INIT_OK);
    assert_diag_zero();

    /* Cond wait/timedwait NATIVE error vs PRECHECK */
    CHECK(arcx_plat_mutex_lock(&m) == 0);
    fault_enable(ARCX_PLAT_FAULT_COND_WAIT, EPERM);
    errno = EAGAIN;
    CHECK(arcx_plat_cond_wait(&c, &m) == ARCX_PLAT_WAIT_ERROR_NATIVE);
    CHECK(errno == EPERM);
    fault_reset();

    fault_enable(ARCX_PLAT_FAULT_COND_TIMEDWAIT, EINVAL);
    errno = EAGAIN;
    CHECK(arcx_plat_cond_timedwait_ms(&c, &m, 5u) == ARCX_PLAT_WAIT_ERROR_NATIVE);
    CHECK(errno == EINVAL);
    fault_reset();
    CHECK(arcx_plat_mutex_unlock(&m) == 0);

    CHECK(arcx_plat_cond_destroy(&c) == 0);
    CHECK(arcx_plat_mutex_destroy(&m) == 0);
}

static void sigusr1_noop_handler(int sig) {
    (void)sig;
}

typedef struct eintr_args {
    pthread_t target;
} eintr_args;

static void *eintr_sender(void *arg) {
    eintr_args *ea = (eintr_args *)arg;
    (void)arcx_plat_wait_slice_ms(15u);
    (void)pthread_kill(ea->target, SIGUSR1);
    return NULL;
}
#else
/* ---- 3b. Windows wrapper fault-injection coverage (NOT native OS errors) ---- */
static void test_windows_wrapper_faults(void) {
    arcx_plat_sync_test_counters cnt;
    arcx_plat_mutex m;
    arcx_plat_cond c;
    memset(&m, 0, sizeof(m));
    memset(&c, 0, sizeof(c));

    /* 1. Mutex Init wrapper fault -> clean failure, zero destroy, healthy retry clears diag */
    fault_reset();
    fault_enable(ARCX_PLAT_FAULT_MUTEX_INIT, (int)ERROR_OUTOFMEMORY);
    SetLastError(ERROR_ACCESS_DENIED);
    CHECK(arcx_plat_mutex_init(&m) == ARCX_PLAT_INIT_ERR_CLEAN);
    CHECK(GetLastError() == ERROR_OUTOFMEMORY);
    CHECK(m.initialized == 0u);
    CHECK(arcx_plat_sync_get_last_diag()->primary_err == (int32_t)ERROR_OUTOFMEMORY);
    CHECK(arcx_plat_sync_get_last_diag()->secondary_attr_destroy_err == 0);
    CHECK(arcx_plat_sync_get_last_diag()->attr_cleanup_unconfirmed == 0u);
    arcx_plat_get_sync_test_counters_for_test(&cnt);
    CHECK(cnt.calls[ARCX_PLAT_FAULT_MUTEX_DESTROY] == 0u);

    fault_reset();
    SetLastError(ERROR_ACCESS_DENIED);
    CHECK(arcx_plat_mutex_init(&m) == ARCX_PLAT_INIT_OK);
    CHECK(GetLastError() == ERROR_SUCCESS);
    CHECK(m.initialized == 1u);
    assert_diag_zero();

    /* 2. Mutex Destroy wrapper fault -> keeps initialized==1, normal destroy succeeds after */
    fault_enable(ARCX_PLAT_FAULT_MUTEX_DESTROY, (int)ERROR_BUSY);
    SetLastError(ERROR_ACCESS_DENIED);
    CHECK(arcx_plat_mutex_destroy(&m) == -1);
    CHECK(GetLastError() == ERROR_BUSY);
    CHECK(m.initialized == 1u);
    fault_reset();
    CHECK(arcx_plat_mutex_destroy(&m) == 0);
    CHECK(GetLastError() == ERROR_SUCCESS);
    CHECK(m.initialized == 0u);

    /* 3. Mutex Unlock wrapper fault -> returns -1, single call (no retry), normal unlock cleans up */
    CHECK(arcx_plat_mutex_init(&m) == ARCX_PLAT_INIT_OK);
    CHECK(arcx_plat_mutex_trylock(&m) == ARCX_PLAT_TRYLOCK_ACQUIRED);
    fault_enable(ARCX_PLAT_FAULT_MUTEX_UNLOCK, (int)ERROR_INVALID_HANDLE);
    SetLastError(ERROR_ACCESS_DENIED);
    CHECK(arcx_plat_mutex_unlock(&m) == -1);
    CHECK(GetLastError() == ERROR_INVALID_HANDLE);
    arcx_plat_get_sync_test_counters_for_test(&cnt);
    CHECK(cnt.calls[ARCX_PLAT_FAULT_MUTEX_UNLOCK] == 1u);
    fault_reset();
    CHECK(arcx_plat_mutex_unlock(&m) == 0);
    CHECK(GetLastError() == ERROR_SUCCESS);

    /* 4. Cond Init wrapper fault -> clean failure, zero destroy, healthy retry clears diag */
    fault_enable(ARCX_PLAT_FAULT_COND_INIT, (int)ERROR_NOT_ENOUGH_MEMORY);
    SetLastError(ERROR_ACCESS_DENIED);
    CHECK(arcx_plat_cond_init(&c) == ARCX_PLAT_INIT_ERR_CLEAN);
    CHECK(GetLastError() == ERROR_NOT_ENOUGH_MEMORY);
    CHECK(c.initialized == 0u);
    CHECK(arcx_plat_sync_get_last_diag()->primary_err == (int32_t)ERROR_NOT_ENOUGH_MEMORY);
    CHECK(arcx_plat_sync_get_last_diag()->secondary_attr_destroy_err == 0);
    CHECK(arcx_plat_sync_get_last_diag()->attr_cleanup_unconfirmed == 0u);
    arcx_plat_get_sync_test_counters_for_test(&cnt);
    CHECK(cnt.calls[ARCX_PLAT_FAULT_COND_DESTROY] == 0u);

    fault_reset();
    SetLastError(ERROR_ACCESS_DENIED);
    CHECK(arcx_plat_cond_init(&c) == ARCX_PLAT_INIT_OK);
    CHECK(GetLastError() == ERROR_SUCCESS);
    CHECK(c.initialized == 1u);
    assert_diag_zero();

    /* 5. Cond Destroy wrapper fault -> keeps initialized==1, normal destroy succeeds after */
    fault_enable(ARCX_PLAT_FAULT_COND_DESTROY, (int)ERROR_BUSY);
    SetLastError(ERROR_ACCESS_DENIED);
    CHECK(arcx_plat_cond_destroy(&c) == -1);
    CHECK(GetLastError() == ERROR_BUSY);
    CHECK(c.initialized == 1u);
    fault_reset();

    /* 6. Cond Wait / TimedWait wrapper faults: ERROR_TIMEOUT vs native error */
    CHECK(arcx_plat_mutex_lock(&m) == 0);
    fault_enable(ARCX_PLAT_FAULT_COND_WAIT, (int)ERROR_GEN_FAILURE);
    SetLastError(ERROR_ACCESS_DENIED);
    CHECK(arcx_plat_cond_wait(&c, &m) == ARCX_PLAT_WAIT_ERROR_NATIVE);
    CHECK(GetLastError() == ERROR_GEN_FAILURE);
    fault_reset();

    fault_enable(ARCX_PLAT_FAULT_COND_TIMEDWAIT, (int)ERROR_TIMEOUT);
    SetLastError(ERROR_ACCESS_DENIED);
    CHECK(arcx_plat_cond_timedwait_ms(&c, &m, 5u) == ARCX_PLAT_WAIT_TIMEOUT);
    CHECK(GetLastError() == ERROR_SUCCESS);
    fault_reset();

    fault_enable(ARCX_PLAT_FAULT_COND_TIMEDWAIT, (int)ERROR_GEN_FAILURE);
    SetLastError(ERROR_ACCESS_DENIED);
    CHECK(arcx_plat_cond_timedwait_ms(&c, &m, 5u) == ARCX_PLAT_WAIT_ERROR_NATIVE);
    CHECK(GetLastError() == ERROR_GEN_FAILURE);
    fault_reset();
    CHECK(arcx_plat_mutex_unlock(&m) == 0);
    CHECK(GetLastError() == ERROR_SUCCESS);

    /* 7. Wait Slice wrapper fault & bounds check */
    fault_enable(ARCX_PLAT_FAULT_WAIT_SLICE, (int)ERROR_GEN_FAILURE);
    SetLastError(ERROR_ACCESS_DENIED);
    CHECK(arcx_plat_wait_slice_ms(5u) == -1);
    CHECK(GetLastError() == ERROR_GEN_FAILURE);
    fault_reset();
    SetLastError(ERROR_ACCESS_DENIED);
    CHECK(arcx_plat_wait_slice_ms(60001u) == -1);
    CHECK(GetLastError() == ERROR_INVALID_PARAMETER);
    SetLastError(ERROR_ACCESS_DENIED);
    CHECK(arcx_plat_wait_slice_ms(UINT32_MAX) == -1);
    CHECK(GetLastError() == ERROR_INVALID_PARAMETER);
    CHECK(arcx_plat_wait_slice_ms(0u) == 0);
    CHECK(GetLastError() == ERROR_SUCCESS);

    CHECK(arcx_plat_cond_destroy(&c) == 0);
    CHECK(GetLastError() == ERROR_SUCCESS);
    CHECK(c.initialized == 0u);
    CHECK(arcx_plat_mutex_destroy(&m) == 0);
    CHECK(GetLastError() == ERROR_SUCCESS);
    CHECK(m.initialized == 0u);
}
#endif

/* ---- 4. Monotonic clock & wait_slice_ms tests ---- */
static int cmp_u64(const void *a, const void *b) {
    uint64_t x = *(const uint64_t *)a;
    uint64_t y = *(const uint64_t *)b;
    return (x > y) - (x < y);
}

static void test_clock_and_wait_slice(void) {
    fault_reset();
    arcx_plat_set_monotonic_hook_for_test(NULL);

    /* Stale error code isolation on monotonic_now_ns() hook & fault paths */
#if !ARCX_TEST_WIN32
    errno = EPERM;
    g_clock_hook_ret = 0u;
    g_clock_hook_set_err = 0;
    arcx_plat_set_monotonic_hook_for_test(clock_hook_cb);
    CHECK(arcx_plat_monotonic_now_ns() == 0u);
    CHECK(errno == 0);

    /* Hook returning 0u WITH explicit OS error must preserve that error */
    errno = EPERM;
    g_clock_hook_ret = 0u;
    g_clock_hook_set_err = 1;
    g_clock_hook_err_val = ENOSYS;
    CHECK(arcx_plat_monotonic_now_ns() == 0u);
    CHECK(errno == ENOSYS);

    /* Hook returning non-zero must clear errno */
    errno = EPERM;
    g_clock_hook_ret = UINT64_C(123456);
    g_clock_hook_set_err = 1;
    g_clock_hook_err_val = EAGAIN;
    CHECK(arcx_plat_monotonic_now_ns() == UINT64_C(123456));
    CHECK(errno == 0);
    arcx_plat_set_monotonic_hook_for_test(NULL);

    /* Injected clock_gettime() failure must propagate actual error (not 0 or stale EPERM) */
    fault_enable(ARCX_PLAT_FAULT_CLOCK_GETTIME, EIO);
    errno = EPERM;
    CHECK(arcx_plat_monotonic_now_ns() == 0u);
    CHECK(errno == EIO);
    fault_reset();
#else
    SetLastError(ERROR_ACCESS_DENIED);
    g_clock_hook_ret = 0u;
    g_clock_hook_set_err = 0;
    arcx_plat_set_monotonic_hook_for_test(clock_hook_cb);
    CHECK(arcx_plat_monotonic_now_ns() == 0u);
    CHECK(GetLastError() == ERROR_SUCCESS);

    /* Hook returning 0u WITH explicit Win32 error must preserve that error */
    SetLastError(ERROR_ACCESS_DENIED);
    g_clock_hook_ret = 0u;
    g_clock_hook_set_err = 1;
    g_clock_hook_err_val = (int)ERROR_GEN_FAILURE;
    CHECK(arcx_plat_monotonic_now_ns() == 0u);
    CHECK(GetLastError() == ERROR_GEN_FAILURE);

    /* Hook returning non-zero must clear LastError */
    SetLastError(ERROR_ACCESS_DENIED);
    g_clock_hook_ret = UINT64_C(123456);
    g_clock_hook_set_err = 1;
    g_clock_hook_err_val = (int)ERROR_ACCESS_DENIED;
    CHECK(arcx_plat_monotonic_now_ns() == UINT64_C(123456));
    CHECK(GetLastError() == ERROR_SUCCESS);
    arcx_plat_set_monotonic_hook_for_test(NULL);

    /* Injected QPF / QPC failures must propagate exact error codes */
    fault_enable(ARCX_PLAT_FAULT_CLOCK_QPF, (int)ERROR_NOT_SUPPORTED);
    SetLastError(ERROR_ACCESS_DENIED);
    CHECK(arcx_plat_monotonic_now_ns() == 0u);
    CHECK(GetLastError() == ERROR_NOT_SUPPORTED);
    fault_reset();

    fault_enable(ARCX_PLAT_FAULT_CLOCK_QPC, (int)ERROR_INVALID_FUNCTION);
    SetLastError(ERROR_ACCESS_DENIED);
    CHECK(arcx_plat_monotonic_now_ns() == 0u);
    CHECK(GetLastError() == ERROR_INVALID_FUNCTION);
    fault_reset();
#endif

    uint64_t t0 = arcx_plat_monotonic_now_ns();
    CHECK(t0 > 0u);
#if !ARCX_TEST_WIN32
    CHECK(errno == 0);
#else
    CHECK(GetLastError() == ERROR_SUCCESS);
#endif
    uint64_t t1 = arcx_plat_monotonic_now_ns();
    CHECK(t1 >= t0);

    /* Bounds & slice_ms == 0 */
    CHECK(arcx_plat_wait_slice_ms(0u) == 0);
#if !ARCX_TEST_WIN32
    CHECK(errno == 0);
    errno = EPERM;
    CHECK(arcx_plat_wait_slice_ms(60001u) == -1 && errno == EINVAL);
    errno = EPERM;
    CHECK(arcx_plat_wait_slice_ms(UINT32_MAX) == -1 && errno == EINVAL);

    /* Fault-injected EINTR -> 0 (errno=0), EIO -> -1 (errno=EIO), sched_yield error */
    fault_enable(ARCX_PLAT_FAULT_WAIT_SLICE, EINTR);
    errno = EPERM;
    CHECK(arcx_plat_wait_slice_ms(5u) == 0);
    CHECK(errno == 0);
    fault_reset();

    fault_enable(ARCX_PLAT_FAULT_WAIT_SLICE, EIO);
    errno = EPERM;
    CHECK(arcx_plat_wait_slice_ms(5u) == -1);
    CHECK(errno == EIO);
    fault_reset();

    fault_enable(ARCX_PLAT_FAULT_SCHED_YIELD, EPERM);
    errno = EAGAIN;
    CHECK(arcx_plat_wait_slice_ms(0u) == -1);
    CHECK(errno == EPERM);
    fault_reset();

    /* Real POSIX signal EINTR early wake test (no hard SLA!) */
    struct sigaction sa;
    struct sigaction old_sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = sigusr1_noop_handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0; /* no SA_RESTART */
    if (sigaction(SIGUSR1, &sa, &old_sa) == 0) {
        eintr_args ea;
        ea.target = pthread_self();
        pthread_t th;
        int cr = pthread_create(&th, NULL, eintr_sender, &ea);
        CHECK(cr == 0);
        if (cr == 0) {
            errno = EPERM;
            int rc = arcx_plat_wait_slice_ms(500u);
            CHECK(rc == 0);
            CHECK(errno == 0);
            CHECK(pthread_join(th, NULL) == 0);
        }
        (void)sigaction(SIGUSR1, &old_sa, NULL);
    }
#endif

    /* Measure real wait_slice_ms(1) & (5) distribution (observational only, no SLA assert!) */
    uint64_t samples[20];
    for (size_t i = 0; i < 20u; i++) {
        uint64_t s = arcx_plat_monotonic_now_ns();
        CHECK(arcx_plat_wait_slice_ms((i < 10u) ? 1u : 5u) == 0);
        uint64_t e = arcx_plat_monotonic_now_ns();
        CHECK(e >= s);
        samples[i] = e - s;
    }
    qsort(samples, 10u, sizeof(uint64_t), cmp_u64);
    qsort(samples + 10u, 10u, sizeof(uint64_t), cmp_u64);
    printf("WAIT_SLICE_1MS_NS: min=%llu p50=%llu p95=%llu max=%llu\n",
           (unsigned long long)samples[0],
           (unsigned long long)samples[5],
           (unsigned long long)samples[9],
           (unsigned long long)samples[9]);
    printf("WAIT_SLICE_5MS_NS: min=%llu p50=%llu p95=%llu max=%llu\n",
           (unsigned long long)samples[10],
           (unsigned long long)samples[15],
           (unsigned long long)samples[19],
           (unsigned long long)samples[19]);
}

/* ---- 5. Concurrent stress: 8 threads x 50,000 + unique thread UIDs ---- */
#define STRESS_THREADS 8
#define STRESS_ITERS   50000u
#define STRESS_MAX_WAIT_NS (UINT64_C(15000) * UINT64_C(1000000))

typedef struct stress_state {
    arcx_plat_mutex mutex;
    arcx_plat_atomic_u32 abort_flag;
    uint64_t counter;
    uint64_t uids[STRESS_THREADS];
    int use_trylock;
    int worker_ok[STRESS_THREADS];
} stress_state;

typedef struct stress_arg {
    stress_state *st;
    int idx;
} stress_arg;

#define FAIL_MSG(msg)                                                            \
    do {                                                                         \
        fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, (msg));        \
        (void)arcx_plat_atomic_u32_inc_seq(&g_failures);                         \
    } while (0)

static void request_stress_abort(stress_state *st) {
    uint32_t exp = 0u;
    (void)arcx_plat_atomic_u32_cas_seq(&st->abort_flag, &exp, 1u);
}

#if ARCX_TEST_WIN32
static unsigned __stdcall stress_worker(void *arg) {
#else
static void *stress_worker(void *arg) {
#endif
    stress_arg *a = (stress_arg *)arg;
    stress_state *st = a->st;
    int ok = 1;
    uint64_t uid1 = arcx_plat_current_thread_uid();
    uint64_t uid2 = arcx_plat_current_thread_uid();
    if (uid1 == 0u || uid1 != uid2) {
        CHECK(uid1 != 0u);
        CHECK(uid1 == uid2);
        request_stress_abort(st);
        ok = 0;
        goto done;
    }
    st->uids[a->idx] = uid1;

    for (uint32_t i = 0u; i < STRESS_ITERS; i++) {
        if (arcx_plat_atomic_u32_load_seq(&st->abort_flag) != 0u) {
            ok = 0;
            goto done;
        }
        if (st->use_trylock) {
            uint64_t spin_start_ns = 0u;
            uint32_t spins = 0u;
            for (;;) {
                arcx_plat_trylock_result r = arcx_plat_mutex_trylock(&st->mutex);
                if (r == ARCX_PLAT_TRYLOCK_ACQUIRED) {
                    break;
                }
                if (r != ARCX_PLAT_TRYLOCK_BUSY) {
                    /* Fail-fast on ARCX_PLAT_TRYLOCK_ERROR: never spin forever. */
                    CHECK(r == ARCX_PLAT_TRYLOCK_BUSY);
                    request_stress_abort(st);
                    ok = 0;
                    goto done;
                }
                if (arcx_plat_atomic_u32_load_seq(&st->abort_flag) != 0u) {
                    ok = 0;
                    goto done;
                }
                if ((spins & 4095u) == 4095u) {
                    uint64_t now_ns = arcx_plat_monotonic_now_ns();
                    if (now_ns == 0u) {
                        FAIL_MSG("stress trylock monotonic clock failed");
                        request_stress_abort(st);
                        ok = 0;
                        goto done;
                    }
                    if (spin_start_ns == 0u) {
                        spin_start_ns = now_ns;
                    } else if (now_ns < spin_start_ns ||
                               (now_ns - spin_start_ns) >= STRESS_MAX_WAIT_NS) {
                        FAIL_MSG("stress trylock timed out");
                        request_stress_abort(st);
                        ok = 0;
                        goto done;
                    }
                }
                spins++;
                arcx_plat_thread_yield();
            }
        } else {
            if (arcx_plat_mutex_lock(&st->mutex) != 0) {
                FAIL_MSG("arcx_plat_mutex_lock failed in stress_worker");
                request_stress_abort(st);
                ok = 0;
                goto done;
            }
        }
        st->counter++;
        if (arcx_plat_mutex_unlock(&st->mutex) != 0) {
            FAIL_MSG("arcx_plat_mutex_unlock failed in stress_worker");
            request_stress_abort(st);
            ok = 0;
            goto done;
        }
    }

done:
    st->worker_ok[a->idx] = ok;
#if ARCX_TEST_WIN32
    return ok ? 0u : 1u;
#else
    return NULL;
#endif
}

static void test_concurrent_stress_and_uids(int use_trylock) {
    stress_state st;
    memset(&st, 0, sizeof(st));
    st.use_trylock = use_trylock;
    arcx_plat_atomic_u32_init(&st.abort_flag, 0u);
    if (arcx_plat_mutex_init(&st.mutex) != ARCX_PLAT_INIT_OK) {
        FAIL_MSG("arcx_plat_mutex_init failed in stress test");
        return;
    }

    stress_arg args[STRESS_THREADS];
    int created_count = 0;
#if ARCX_TEST_WIN32
    HANDLE th[STRESS_THREADS];
    for (int i = 0; i < STRESS_THREADS; i++) {
        th[i] = NULL;
    }
    for (int i = 0; i < STRESS_THREADS; i++) {
        args[i].st = &st;
        args[i].idx = i;
        uintptr_t h = _beginthreadex(NULL, 0u, stress_worker, &args[i], 0u, NULL);
        if (h == 0u) {
            CHECK(h != 0u);
            uint32_t exp = 0u;
            (void)arcx_plat_atomic_u32_cas_seq(&st.abort_flag, &exp, 1u);
            break;
        }
        th[i] = (HANDLE)h;
        created_count++;
    }
    for (int i = 0; i < created_count; i++) {
        if (th[i] != NULL) {
            DWORD wr = WaitForSingleObject(th[i], INFINITE);
            CHECK(wr == WAIT_OBJECT_0);
            DWORD exit_code = 1u;
            CHECK(GetExitCodeThread(th[i], &exit_code) != 0);
            CHECK(exit_code == 0u);
            CHECK(CloseHandle(th[i]) != 0);
            th[i] = NULL;
        }
    }
#else
    pthread_t th[STRESS_THREADS];
    memset(th, 0, sizeof(th));
    for (int i = 0; i < STRESS_THREADS; i++) {
        args[i].st = &st;
        args[i].idx = i;
        int cr = pthread_create(&th[i], NULL, stress_worker, &args[i]);
        if (cr != 0) {
            CHECK(cr == 0);
            uint32_t exp = 0u;
            (void)arcx_plat_atomic_u32_cas_seq(&st.abort_flag, &exp, 1u);
            break;
        }
        created_count++;
    }
    for (int i = 0; i < created_count; i++) {
        CHECK(pthread_join(th[i], NULL) == 0);
    }
#endif

    CHECK(created_count == STRESS_THREADS);
    if (created_count == STRESS_THREADS &&
        arcx_plat_atomic_u32_load_seq(&st.abort_flag) == 0u) {
        CHECK(st.counter == (uint64_t)STRESS_THREADS * (uint64_t)STRESS_ITERS);
        /* Verify all 8 thread UIDs are distinct and non-zero (and differ from main thread) */
        uint64_t main_uid = arcx_plat_current_thread_uid();
        CHECK(main_uid != 0u);
        for (int i = 0; i < STRESS_THREADS; i++) {
            CHECK(st.worker_ok[i] == 1);
            CHECK(st.uids[i] != 0u);
            CHECK(st.uids[i] != main_uid);
            for (int j = i + 1; j < STRESS_THREADS; j++) {
                CHECK(st.uids[i] != st.uids[j]);
            }
        }
    }
    CHECK(arcx_plat_mutex_destroy(&st.mutex) == 0);
}

/* ---- 6. Deterministic CondVar signal / broadcast tests (no fixed Sleep sync) ---- */
#define COND_BROADCAST_WAITERS 8
#define COND_REG_TIMEOUT_NS    (UINT64_C(5000) * UINT64_C(1000000))
#define COND_WAITER_TIMEOUT_MS 10000u

typedef struct cond_state {
    arcx_plat_mutex mutex;
    arcx_plat_cond cond;
    int waiters;
    int ready;
    int abort_wait;
    int exited;
    int woke_ready;
    int use_untimed_wait;
    int worker_ok[COND_BROADCAST_WAITERS];
} cond_state;

typedef struct cond_arg {
    cond_state *cs;
    int idx;
} cond_arg;

#if ARCX_TEST_WIN32
static unsigned __stdcall cond_waiter(void *arg) {
#else
static void *cond_waiter(void *arg) {
#endif
    cond_arg *ca = (cond_arg *)arg;
    cond_state *cs = ca->cs;
    int ok = 1;

    if (arcx_plat_mutex_lock(&cs->mutex) != 0) {
        FAIL_MSG("cond_waiter lock failed");
        cs->worker_ok[ca->idx] = 0;
#if ARCX_TEST_WIN32
        return 1u;
#else
        return NULL;
#endif
    }

    /* Register BEFORE calling wait/timedwait_ms while still holding cs->mutex so that
     * the main thread observing waiters == N under cs->mutex proves every waiter
     * has entered the wait path (or is atomically releasing cs->mutex inside wait). */
    cs->waiters++;
    while (!cs->ready && !cs->abort_wait) {
        arcx_plat_wait_result wr = cs->use_untimed_wait
            ? arcx_plat_cond_wait(&cs->cond, &cs->mutex)
            : arcx_plat_cond_timedwait_ms(&cs->cond, &cs->mutex, COND_WAITER_TIMEOUT_MS);
        if (wr != ARCX_PLAT_WAIT_SIGNALED) {
            CHECK(wr == ARCX_PLAT_WAIT_SIGNALED);
            ok = 0;
            break;
        }
    }
    if (cs->ready && !cs->abort_wait && ok) {
        cs->woke_ready++;
    } else {
        ok = 0;
    }
    cs->exited++;
    cs->worker_ok[ca->idx] = ok;

    /* Do not mutate cs->worker_ok outside cs->mutex (keeps TSan race-free);
     * unlock failures are reported via FAIL_MSG and Win32 thread exit code. */
    if (arcx_plat_mutex_unlock(&cs->mutex) != 0) {
        FAIL_MSG("cond_waiter unlock failed");
        ok = 0;
    }
#if ARCX_TEST_WIN32
    return ok ? 0u : 1u;
#else
    return NULL;
#endif
}

static int wait_for_cond_waiters(cond_state *cs, int expected, uint64_t timeout_ns) {
    uint64_t start_ns = arcx_plat_monotonic_now_ns();
    if (start_ns == 0u) {
        return 0;
    }
    for (;;) {
        if (arcx_plat_mutex_lock(&cs->mutex) != 0) {
            return 0;
        }
        int cur = cs->waiters;
        if (arcx_plat_mutex_unlock(&cs->mutex) != 0) {
            return 0;
        }
        if (cur >= expected) {
            return 1;
        }
        uint64_t now_ns = arcx_plat_monotonic_now_ns();
        if (now_ns == 0u || now_ns < start_ns || (now_ns - start_ns) >= timeout_ns) {
            return 0;
        }
        arcx_plat_thread_yield();
    }
}

static void abort_and_wake_cond_waiters(cond_state *cs) {
    if (arcx_plat_mutex_lock(&cs->mutex) == 0) {
        cs->abort_wait = 1;
        (void)arcx_plat_cond_broadcast(&cs->cond);
        (void)arcx_plat_mutex_unlock(&cs->mutex);
    }
}

static void run_cond_case(int num_waiters, int use_broadcast, int use_untimed_wait) {
    cond_state cs;
    memset(&cs, 0, sizeof(cs));
    cs.use_untimed_wait = use_untimed_wait;
    if (arcx_plat_mutex_init(&cs.mutex) != ARCX_PLAT_INIT_OK) {
        FAIL_MSG("cond case mutex_init failed");
        return;
    }
    if (arcx_plat_cond_init(&cs.cond) != ARCX_PLAT_INIT_OK) {
        FAIL_MSG("cond case cond_init failed");
        CHECK(arcx_plat_mutex_destroy(&cs.mutex) == 0);
        return;
    }

    cond_arg args[COND_BROADCAST_WAITERS];
    int created_count = 0;
    int create_ok = 1;
#if ARCX_TEST_WIN32
    HANDLE ws[COND_BROADCAST_WAITERS];
    for (int i = 0; i < COND_BROADCAST_WAITERS; i++) {
        ws[i] = NULL;
    }
    for (int i = 0; i < num_waiters; i++) {
        args[i].cs = &cs;
        args[i].idx = i;
        uintptr_t h = _beginthreadex(NULL, 0u, cond_waiter, &args[i], 0u, NULL);
        if (h == 0u) {
            CHECK(h != 0u);
            create_ok = 0;
            break;
        }
        ws[i] = (HANDLE)h;
        created_count++;
    }
#else
    pthread_t ws[COND_BROADCAST_WAITERS];
    memset(ws, 0, sizeof(ws));
    for (int i = 0; i < num_waiters; i++) {
        args[i].cs = &cs;
        args[i].idx = i;
        int cr = pthread_create(&ws[i], NULL, cond_waiter, &args[i]);
        if (cr != 0) {
            CHECK(cr == 0);
            create_ok = 0;
            break;
        }
        created_count++;
    }
#endif

    int all_registered = 0;
    if (create_ok) {
        all_registered = wait_for_cond_waiters(&cs, num_waiters, COND_REG_TIMEOUT_NS);
        CHECK(all_registered == 1);
    }

    if (create_ok && all_registered) {
        CHECK(arcx_plat_mutex_lock(&cs.mutex) == 0);
        CHECK(cs.waiters == num_waiters);
        cs.ready = 1;
        if (use_broadcast) {
            CHECK(arcx_plat_cond_broadcast(&cs.cond) == 0);
        } else {
            CHECK(arcx_plat_cond_signal(&cs.cond) == 0);
        }
        CHECK(arcx_plat_mutex_unlock(&cs.mutex) == 0);
    } else {
        abort_and_wake_cond_waiters(&cs);
    }

    /* Always join ONLY threads that were successfully created. */
#if ARCX_TEST_WIN32
    for (int i = 0; i < created_count; i++) {
        if (ws[i] != NULL) {
            DWORD wr = WaitForSingleObject(ws[i], INFINITE);
            CHECK(wr == WAIT_OBJECT_0);
            DWORD exit_code = 1u;
            CHECK(GetExitCodeThread(ws[i], &exit_code) != 0);
            if (create_ok && all_registered) {
                CHECK(exit_code == 0u);
            }
            CHECK(CloseHandle(ws[i]) != 0);
            ws[i] = NULL;
        }
    }
#else
    for (int i = 0; i < created_count; i++) {
        CHECK(pthread_join(ws[i], NULL) == 0);
    }
#endif

    if (create_ok && all_registered) {
        CHECK(cs.waiters == num_waiters);
        CHECK(cs.exited == num_waiters);
        CHECK(cs.woke_ready == num_waiters);
        for (int i = 0; i < num_waiters; i++) {
            CHECK(cs.worker_ok[i] == 1);
        }
    }

    CHECK(arcx_plat_cond_destroy(&cs.cond) == 0);
    CHECK(arcx_plat_mutex_destroy(&cs.mutex) == 0);
}

static void test_cond_signal_and_broadcast(void) {
    run_cond_case(1, 0, 0);
    run_cond_case(1, 0, 1);
    run_cond_case(COND_BROADCAST_WAITERS, 1, 0);
}

int main(void) {
    arcx_plat_atomic_u32_init(&g_failures, 0u);
    test_atomics_and_flags();
    test_mutex_cond_basics();
#if !ARCX_TEST_WIN32
    test_posix_branches_a_to_e();
#else
    test_windows_wrapper_faults();
#endif
    test_clock_and_wait_slice();
    test_concurrent_stress_and_uids(0);
    test_concurrent_stress_and_uids(1);
    test_cond_signal_and_broadcast();

    uint32_t fails = arcx_plat_atomic_u32_load_seq(&g_failures);
    if (fails != 0u) {
        fprintf(stderr, "PLATFORM_SYNC_TEST_FAILED failures=%u\n", fails);
        return 1;
    }
    printf("PLATFORM_SYNC_TEST_PASS\n");
    return 0;
}
