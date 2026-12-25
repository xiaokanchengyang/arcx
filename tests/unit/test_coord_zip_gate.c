#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#  define _POSIX_C_SOURCE 200809L
#endif

#include "coord/coord_internal.h"
#include "arcx/context.h"
#include "arcx/error.h"
#include "arcx/types.h"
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
#  define ARCX_TEST_WIN32 0
#endif

#define TEST_WATCHDOG_MS UINT64_C(10000)
#define TEST_POOL_CAP    32u

static arcx_plat_atomic_u32 g_failures;
static arcx_backend_coordinator g_coord_pool[TEST_POOL_CAP];
static uint32_t g_pool_used = 0u;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, #cond);    \
            (void)arcx_plat_atomic_u32_inc_seq(&g_failures);                     \
        }                                                                        \
    } while (0)

typedef int (*test_thread_fn)(void *arg);

typedef struct test_thread {
#if ARCX_TEST_WIN32
    HANDLE handle;
#else
    pthread_t handle;
#endif
    test_thread_fn fn;
    void *arg;
    int rc;
    int started;
} test_thread;

#if ARCX_TEST_WIN32
static unsigned __stdcall test_thread_entry(void *param) {
    test_thread *t = (test_thread *)param;
    t->rc = t->fn(t->arg);
    return 0u;
}
#else
static void *test_thread_entry(void *param) {
    test_thread *t = (test_thread *)param;
    t->rc = t->fn(t->arg);
    return NULL;
}
#endif

static int test_thread_start(test_thread *t, test_thread_fn fn, void *arg) {
    memset(t, 0, sizeof(*t));
    t->fn = fn;
    t->arg = arg;
#if ARCX_TEST_WIN32
    uintptr_t h = _beginthreadex(NULL, 0u, test_thread_entry, t, 0u, NULL);
    if (h == 0u) {
        return -1;
    }
    t->handle = (HANDLE)h;
    t->started = 1;
    return 0;
#else
    if (pthread_create(&t->handle, NULL, test_thread_entry, t) != 0) {
        return -1;
    }
    t->started = 1;
    return 0;
#endif
}

static int test_thread_join(test_thread *t, int *out_rc) {
    if (!t->started) {
        return -1;
    }
#if ARCX_TEST_WIN32
    DWORD wr = WaitForSingleObject(t->handle, (DWORD)TEST_WATCHDOG_MS);
    (void)CloseHandle(t->handle);
    t->started = 0;
    if (wr != WAIT_OBJECT_0) {
        return -1;
    }
#else
    if (pthread_join(t->handle, NULL) != 0) {
        t->started = 0;
        return -1;
    }
    t->started = 0;
#endif
    if (out_rc != NULL) {
        *out_rc = t->rc;
    }
    return 0;
}

static int wait_flag_until_nonzero(arcx_plat_atomic_u32 *flag, uint64_t timeout_ms) {
    uint64_t start = arcx_plat_monotonic_now_ns();
    if (start == 0u) {
        return 0;
    }
    for (;;) {
        if (arcx_plat_atomic_u32_load_seq(flag) != 0u) {
            return 1;
        }
        uint64_t now = arcx_plat_monotonic_now_ns();
        if (now == 0u || now < start) {
            return 0;
        }
        if ((now - start) / UINT64_C(1000000) >= timeout_ms) {
            return 0;
        }
        arcx_plat_thread_yield();
    }
}

static void clear_all_hooks(void) {
    arcx_coord_set_pause_hook_for_test(NULL, NULL);
    arcx_coord_set_destroy_order_hook_for_test(ARCX_COORD_DESTROY_ORDER_CACHE_FIRST);
    arcx_coord_set_mutex_fault_hook_for_test(NULL, NULL);
    arcx_coord_set_thread_clock_hook_for_test(NULL, NULL);
    arcx_plat_set_sync_fault_hook_for_test(NULL);
    arcx_plat_set_monotonic_hook_for_test(NULL);
}

static void init_test_cnt_atomics(arcx_coord_test_counters_atomic *tc) {
    arcx_plat_atomic_u32_init(&tc->cache_init_count, 0u);
    arcx_plat_atomic_u32_init(&tc->zip_init_count, 0u);
    arcx_plat_atomic_u32_init(&tc->cache_destroy_count, 0u);
    arcx_plat_atomic_u32_init(&tc->zip_destroy_count, 0u);
    arcx_plat_atomic_u32_init(&tc->rollback_destroy_count, 0u);
    arcx_plat_atomic_u32_init(&tc->attr_init_count, 0u);
    arcx_plat_atomic_u32_init(&tc->attr_destroy_count, 0u);
    arcx_plat_atomic_u32_init(&tc->cache_lock_attempts, 0u);
    arcx_plat_atomic_u32_init(&tc->zip_lock_attempts, 0u);
    arcx_plat_atomic_u32_init(&tc->cache_unlock_count, 0u);
    arcx_plat_atomic_u32_init(&tc->zip_unlock_count, 0u);
    arcx_plat_atomic_u32_init(&tc->shared_write_count, 0u);
    arcx_plat_atomic_u32_init(&tc->sf_budget_seq_inc_count, 0u);
    arcx_plat_atomic_u32_init(&tc->zip_gate_seq_inc_count, 0u);
    arcx_plat_atomic_u32_init(&tc->drain_seq_inc_count, 0u);
    arcx_plat_atomic_u32_init(&tc->try_quarantine_count, 0u);
    arcx_plat_atomic_u32_init(&tc->last_try_quarantine_rc_bits, 0u);
    arcx_plat_atomic_u32_init(&tc->last_latch_poison_rc_bits, 0u);
    arcx_plat_atomic_u32_init(&tc->post_destroy_op_count, 0u);
    arcx_plat_atomic_u32_init(&tc->reset_count, 0u);
    arcx_plat_atomic_u32_init(&tc->free_count, 0u);
    arcx_plat_atomic_u32_init(&tc->waiter_begin_commit_ok, 0u);
    arcx_plat_atomic_u32_init(&tc->waiter_end_commit_calls, 0u);
    arcx_plat_atomic_u32_init(&tc->waiter_lock_attempts, 0u);
    arcx_plat_atomic_u32_init(&tc->waiter_shared_writes, 0u);
}

static arcx_backend_coordinator *alloc_coord(void) {
    CHECK(g_pool_used < TEST_POOL_CAP);
    if (g_pool_used >= TEST_POOL_CAP) {
        abort();
    }
    arcx_backend_coordinator *c = &g_coord_pool[g_pool_used++];
    memset(c, 0, sizeof(*c));
    arcx_plat_atomic_u32_init(&c->coord_ctrl, ARCX_COORD_PACK(ARCX_COORD_UNINIT, 0u));
    arcx_plat_atomic_u32_init(&c->sf_budget_seq, 0u);
    arcx_plat_atomic_u32_init(&c->zip_gate_seq, 0u);
    arcx_plat_atomic_u32_init(&c->drain_seq, 0u);
    arcx_plat_atomic_u32_init(&c->quarantine_reason, (uint32_t)ARCX_COORD_QREASON_NONE);
    init_test_cnt_atomics(&c->test_cnt);
    CHECK(arcx_plat_mutex_init(&c->cache_mutex) == ARCX_PLAT_INIT_OK);
    CHECK(arcx_plat_mutex_init(&c->zip_gate_mutex) == ARCX_PLAT_INIT_OK);
    c->cache_life = ARCX_MUTEX_LIFE_LIVE;
    c->zip_gate_life = ARCX_MUTEX_LIFE_LIVE;
    CHECK(arcx_coord_init_activate(c) == ARCX_COORD_CTRL_OK);
    return c;
}

static void seed_zip(arcx_backend_coordinator *c, uint32_t busy, uint32_t waiters) {
    arcx_coord_seed_state s;
    memset(&s, 0, sizeof(s));
    s.set_zip_domain = 1u;
    s.zip_gate_busy = busy;
    s.zip_gate_waiters = waiters;
    arcx_coord_seed_state_for_test(c, &s);
}

/* Unlock fault injection controller */
typedef struct unlock_fault_ctrl {
    arcx_plat_atomic_u32 arm;
    arcx_plat_atomic_u32 skip_count;
} unlock_fault_ctrl;

static unlock_fault_ctrl g_uf;

static int unlock_fault_cb(arcx_plat_sync_fault_op op, uint32_t call_ordinal, int *out_err) {
    (void)call_ordinal;
    if (op != ARCX_PLAT_FAULT_MUTEX_UNLOCK) {
        return 0;
    }
    if (arcx_plat_atomic_u32_load_seq(&g_uf.arm) == 0u) {
        return 0;
    }
    uint32_t skips = arcx_plat_atomic_u32_load_seq(&g_uf.skip_count);
    if (skips > 0u) {
        uint32_t exp = skips;
        (void)arcx_plat_atomic_u32_cas_seq(&g_uf.skip_count, &exp, skips - 1u);
        return 0;
    }
    arcx_plat_atomic_u32_init(&g_uf.arm, 0u);
    *out_err = EPERM;
    return 1;
}

/* Pause gate */
typedef struct pause_gate {
    arcx_plat_atomic_u32 hit;
    arcx_plat_atomic_u32 release;
    arcx_plat_atomic_u32 fired;
    arcx_coord_pause_point target;
    arcx_backend_coordinator *coord;
} pause_gate;

static void pause_gate_init(pause_gate *g, arcx_backend_coordinator *c, arcx_coord_pause_point pt) {
    arcx_plat_atomic_u32_init(&g->hit, 0u);
    arcx_plat_atomic_u32_init(&g->release, 0u);
    arcx_plat_atomic_u32_init(&g->fired, 0u);
    g->target = pt;
    g->coord = c;
}

static void pause_gate_cb(
    arcx_coord_pause_point point,
    arcx_backend_coordinator *c,
    void *user_data
) {
    pause_gate *g = (pause_gate *)user_data;
    if (point != g->target || (g->coord != NULL && c != g->coord)) {
        return;
    }
    uint32_t exp = 0u;
    if (!arcx_plat_atomic_u32_cas_seq(&g->fired, &exp, 1u)) {
        return;
    }
    (void)arcx_plat_atomic_u32_inc_seq(&g->hit);
    (void)wait_flag_until_nonzero(&g->release, TEST_WATCHDOG_MS);
}

/* Thread-scoped clock hook */
typedef struct clock_seq {
    arcx_plat_atomic_u32 calls;
    arcx_plat_atomic_u32 fail_on_call; /* 1-based; 0 = never fail */
    uint64_t base_ns;
} clock_seq;

static uint64_t clock_seq_cb(void *user_data) {
    clock_seq *ck = (clock_seq *)user_data;
    uint32_t n = arcx_plat_atomic_u32_inc_seq(&ck->calls);
    uint32_t fail_at = arcx_plat_atomic_u32_load_seq(&ck->fail_on_call);
    if (fail_at != 0u && n >= fail_at) {
        return 0u;
    }
    return ck->base_ns + (uint64_t)n * UINT64_C(1000000);
}

/* Contention stress worker */
#define GATE_THREADS 6u
#define GATE_ITERS   200u

typedef struct gate_stress_arg {
    arcx_backend_coordinator *c;
    arcx_plat_atomic_u32 *inside;
    arcx_plat_atomic_u32 *errs;
} gate_stress_arg;

static int gate_stress_worker(void *arg) {
    gate_stress_arg *a = (gate_stress_arg *)arg;
    for (uint32_t i = 0u; i < GATE_ITERS; i++) {
        arcx_coord_status rc = arcx_coord_zip_gate_acquire(
            a->c, NULL, 0u, ARCX_COORD_LOCK_MAX_WAIT_MS
        );
        if (rc != ARCX_COORD_STATUS_OK) {
            (void)arcx_plat_atomic_u32_inc_seq(a->errs);
            return 1;
        }
        uint32_t prev = arcx_plat_atomic_u32_inc_seq(a->inside) - 1u;
        if (prev != 0u) {
            /* Mutual exclusion violated */
            (void)arcx_plat_atomic_u32_inc_seq(a->errs);
        }
        arcx_plat_thread_yield();
        uint32_t cur = arcx_plat_atomic_u32_load_seq(a->inside);
        while (!arcx_plat_atomic_u32_cas_seq(a->inside, &cur, cur - 1u)) {
        }
        if (arcx_coord_zip_gate_release(a->c) != ARCX_COORD_STATUS_OK) {
            (void)arcx_plat_atomic_u32_inc_seq(a->errs);
            return 2;
        }
    }
    return 0;
}

typedef struct waiter_arg {
    arcx_backend_coordinator *c;
    arcx_coord_status rc;
    arcx_context *ctx;
    clock_seq *ck;
    uint32_t wait_ms;
} waiter_arg;

static int waiter_thread_fn(void *arg) {
    waiter_arg *a = (waiter_arg *)arg;
    if (a->ck != NULL) {
        arcx_coord_set_thread_clock_hook_for_test(clock_seq_cb, a->ck);
    }
    a->rc = arcx_coord_zip_gate_acquire(a->c, a->ctx, 0u, a->wait_ms);
    arcx_coord_set_thread_clock_hook_for_test(NULL, NULL);
    return 0;
}

static void test_zip_gate_normal_and_contention(void) {
    clear_all_hooks();
    arcx_backend_coordinator *c = alloc_coord();

    /* Prechecks */
    CHECK(arcx_coord_zip_gate_acquire(NULL, NULL, 0u, 100u) == ARCX_COORD_STATUS_INVALID_ARG);
    CHECK(arcx_coord_zip_gate_acquire(c, NULL, 0u, ARCX_PLAT_WAIT_MAX_MS + 1u) ==
          ARCX_COORD_STATUS_INVALID_ARG);
    CHECK(arcx_coord_zip_gate_release(NULL) == ARCX_COORD_STATUS_INVALID_ARG);

    /* Single cycle */
    CHECK(arcx_coord_zip_gate_acquire(c, NULL, 0u, 1000u) == ARCX_COORD_STATUS_OK);
    CHECK(arcx_coord_zip_gate_release(c) == ARCX_COORD_STATUS_OK);
    CHECK(arcx_coord_get_zip_gate_waiters_for_test(c) == 0u);

    /* Multi-thread mutual exclusion contention */
    arcx_plat_atomic_u32 inside, errs;
    arcx_plat_atomic_u32_init(&inside, 0u);
    arcx_plat_atomic_u32_init(&errs, 0u);
    gate_stress_arg arg;
    arg.c = c;
    arg.inside = &inside;
    arg.errs = &errs;

    test_thread threads[GATE_THREADS];
    for (uint32_t i = 0u; i < GATE_THREADS; i++) {
        CHECK(test_thread_start(&threads[i], gate_stress_worker, &arg) == 0);
    }
    for (uint32_t i = 0u; i < GATE_THREADS; i++) {
        int wrc = -1;
        CHECK(test_thread_join(&threads[i], &wrc) == 0 && wrc == 0);
    }
    CHECK(arcx_plat_atomic_u32_load_seq(&errs) == 0u);
    CHECK(arcx_plat_atomic_u32_load_seq(&inside) == 0u);
    CHECK(arcx_coord_get_zip_gate_waiters_for_test(c) == 0u);
    CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_OK);
}

static void test_zip_gate_overflow_and_corruption(void) {
    clear_all_hooks();

    /* zip_gate_waiters == UINT32_MAX overflow guard */
    {
        arcx_backend_coordinator *c = alloc_coord();
        seed_zip(c, 1u, UINT32_MAX);
        CHECK(arcx_coord_zip_gate_acquire(c, NULL, 0u, 1000u) ==
              ARCX_COORD_STATUS_RESOURCE_LIMIT);
        CHECK(arcx_coord_get_zip_gate_waiters_for_test(c) == UINT32_MAX);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_ACTIVE);

        /* Restore clean state and shut down */
        seed_zip(c, 0u, 0u);
        CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_OK);
    }

    /* Double release (busy == 0) -> latch_poison, INTERNAL, no inc_seq */
    {
        arcx_backend_coordinator *c = alloc_coord();
        uint32_t sf0 = 0u, zg0 = 0u, d0 = 0u;
        arcx_coord_get_seq_values_for_test(c, &sf0, &zg0, &d0);
        CHECK(arcx_coord_zip_gate_release(c) == ARCX_COORD_STATUS_INTERNAL);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_POISONED);
        uint32_t sf1 = 0u, zg1 = 0u, d1 = 0u;
        arcx_coord_get_seq_values_for_test(c, &sf1, &zg1, &d1);
        CHECK(zg1 == zg0 && d1 == d0);
    }

    /* Corrupted busy == 2 -> latch_poison, INTERNAL, no inc_seq */
    {
        arcx_backend_coordinator *c = alloc_coord();
        seed_zip(c, 2u, 0u);
        uint32_t sf0 = 0u, zg0 = 0u, d0 = 0u;
        arcx_coord_get_seq_values_for_test(c, &sf0, &zg0, &d0);
        CHECK(arcx_coord_zip_gate_release(c) == ARCX_COORD_STATUS_INTERNAL);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_POISONED);
        uint32_t sf1 = 0u, zg1 = 0u, d1 = 0u;
        arcx_coord_get_seq_values_for_test(c, &sf1, &zg1, &d1);
        CHECK(zg1 == zg0 && d1 == d0);
    }
}

static void test_zip_gate_unlock_faults(void) {
    clear_all_hooks();

    /* 1. unlock != 0 inside zip_gate_release */
    {
        arcx_backend_coordinator *c = alloc_coord();
        CHECK(arcx_coord_zip_gate_acquire(c, NULL, 0u, 1000u) == ARCX_COORD_STATUS_OK);
        uint32_t sf0 = 0u, zg0 = 0u, d0 = 0u;
        arcx_coord_get_seq_values_for_test(c, &sf0, &zg0, &d0);

        arcx_plat_atomic_u32_init(&g_uf.skip_count, 0u);
        arcx_plat_atomic_u32_init(&g_uf.arm, 1u);
        arcx_plat_set_sync_fault_hook_for_test(unlock_fault_cb);

        CHECK(arcx_coord_zip_gate_release(c) == ARCX_COORD_STATUS_INTERNAL);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_POISONED);
        uint32_t sf1 = 0u, zg1 = 0u, d1 = 0u;
        arcx_coord_get_seq_values_for_test(c, &sf1, &zg1, &d1);
        CHECK(zg1 == zg0 && d1 == d0);

        arcx_plat_set_sync_fault_hook_for_test(NULL);
        CHECK(arcx_plat_mutex_unlock(&c->zip_gate_mutex) == 0);
    }

    /* 2. unlock != 0 inside pred == true of zip_gate_acquire */
    {
        arcx_backend_coordinator *c = alloc_coord();
        arcx_plat_atomic_u32_init(&g_uf.skip_count, 0u);
        arcx_plat_atomic_u32_init(&g_uf.arm, 1u);
        arcx_plat_set_sync_fault_hook_for_test(unlock_fault_cb);

        CHECK(arcx_coord_zip_gate_acquire(c, NULL, 0u, 1000u) == ARCX_COORD_STATUS_INTERNAL);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_POISONED);

        arcx_plat_set_sync_fault_hook_for_test(NULL);
        CHECK(arcx_plat_mutex_unlock(&c->zip_gate_mutex) == 0);
    }

    /* 3. unlock != 0 inside cleanup_waiter: */
    {
        arcx_backend_coordinator *c = alloc_coord();
        seed_zip(c, 1u, 0u);

        pause_gate g;
        pause_gate_init(&g, c, ARCX_COORD_PAUSE_REGISTERED_BEFORE_FIRST_SLEEP);
        arcx_coord_set_pause_hook_for_test(pause_gate_cb, &g);

        arcx_context_options opts;
        arcx_error *err = NULL;
        CHECK(arcx_context_options_init(&opts, (uint32_t)sizeof(opts), &err) == ARCX_STATUS_OK);
        arcx_context *ctx = arcx_context_create(&opts, &err);
        CHECK(ctx != NULL);

        waiter_arg wa;
        memset(&wa, 0, sizeof(wa));
        wa.c = c;
        wa.ctx = ctx;
        wa.wait_ms = ARCX_COORD_LOCK_MAX_WAIT_MS;
        test_thread wt;
        CHECK(test_thread_start(&wt, waiter_thread_fn, &wa) == 0);
        CHECK(wait_flag_until_nonzero(&g.hit, TEST_WATCHDOG_MS) == 1);

        CHECK(arcx_coord_get_zip_gate_waiters_for_test(c) == 1u);
        arcx_context_request_cancel(ctx);

        /* Arm unlock fault for the cleanup_waiter unlock call */
        arcx_plat_atomic_u32_init(&g_uf.skip_count, 0u);
        arcx_plat_atomic_u32_init(&g_uf.arm, 1u);
        arcx_plat_set_sync_fault_hook_for_test(unlock_fault_cb);
        arcx_plat_atomic_u32_inc_seq(&g.release);

        int wrc = -1;
        CHECK(test_thread_join(&wt, &wrc) == 0 && wrc == 0);
        arcx_coord_set_pause_hook_for_test(NULL, NULL);
        arcx_plat_set_sync_fault_hook_for_test(NULL);
        CHECK(wa.rc == ARCX_COORD_STATUS_INTERNAL);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_POISONED);
        arcx_context_destroy(ctx);
        /* Note: skipped unlock occurred on waiter thread; keep c poisoned in static pool. */
    }
}

static void test_zip_gate_clock_fault_retains_waiters(void) {
    clear_all_hooks();
    arcx_backend_coordinator *c = alloc_coord();
    seed_zip(c, 1u, 0u);

    pause_gate g;
    pause_gate_init(&g, c, ARCX_COORD_PAUSE_REGISTERED_BEFORE_FIRST_SLEEP);
    arcx_coord_set_pause_hook_for_test(pause_gate_cb, &g);

    clock_seq ck;
    memset(&ck, 0, sizeof(ck));
    arcx_plat_atomic_u32_init(&ck.calls, 0u);
    arcx_plat_atomic_u32_init(&ck.fail_on_call, 0u);
    ck.base_ns = UINT64_C(1000) * UINT64_C(1000000);

    waiter_arg wa;
    memset(&wa, 0, sizeof(wa));
    wa.c = c;
    wa.ck = &ck;
    wa.wait_ms = ARCX_COORD_LOCK_MAX_WAIT_MS;
    test_thread wt;
    CHECK(test_thread_start(&wt, waiter_thread_fn, &wa) == 0);
    CHECK(wait_flag_until_nonzero(&g.hit, TEST_WATCHDOG_MS) == 1);

    CHECK(arcx_coord_get_zip_gate_waiters_for_test(c) == 1u);
    /* Trigger clock failure on next call inside waiter thread */
    uint32_t fail_at = arcx_plat_atomic_u32_load_seq(&ck.calls) + 1u;
    uint32_t exp_fail = 0u;
    (void)arcx_plat_atomic_u32_cas_seq(&ck.fail_on_call, &exp_fail, fail_at);
    arcx_plat_atomic_u32_inc_seq(&g.release);

    int wrc = -1;
    CHECK(test_thread_join(&wt, &wrc) == 0 && wrc == 0);
    arcx_coord_set_pause_hook_for_test(NULL, NULL);

    CHECK(wa.rc == ARCX_COORD_STATUS_INTERNAL);
    CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_POISONED);
    /* Must bypass cleanup_waiter and retain zip_gate_waiters == 1 fail-closed! */
    CHECK(arcx_coord_get_zip_gate_waiters_for_test(c) == 1u);
}

static void test_zip_gate_underflow_guard(void) {
    clear_all_hooks();
    /* Verify runtime -DNDEBUG safety guard: registered == 1 with zip_gate_waiters == 0 fails closed */
    arcx_backend_coordinator *c = alloc_coord();
    seed_zip(c, 1u, 0u);

    pause_gate g;
    pause_gate_init(&g, c, ARCX_COORD_PAUSE_REGISTERED_BEFORE_FIRST_SLEEP);
    arcx_coord_set_pause_hook_for_test(pause_gate_cb, &g);

    waiter_arg wa;
    memset(&wa, 0, sizeof(wa));
    wa.c = c;
    wa.wait_ms = ARCX_COORD_LOCK_MAX_WAIT_MS;
    test_thread wt;
    CHECK(test_thread_start(&wt, waiter_thread_fn, &wa) == 0);
    CHECK(wait_flag_until_nonzero(&g.hit, TEST_WATCHDOG_MS) == 1);

    CHECK(arcx_coord_get_zip_gate_waiters_for_test(c) == 1u);
    /* Corrupt zip_gate_waiters to 0 and release zip_gate_busy under zip_gate_mutex */
    arcx_coord_commit_permit p = ARCX_COORD_COMMIT_PERMIT_INIT;
    CHECK(arcx_coord_begin_commit(c, 0, &p) == ARCX_COORD_CTRL_OK);
    CHECK(arcx_coord_mutex_lock_or_poison(c, &c->zip_gate_mutex, &p, NULL, 0u, 1000u) ==
          ARCX_COORD_LOCK_OK);
    c->zip_gate_busy = 0u;
    c->zip_gate_waiters = 0u;
    CHECK(arcx_plat_mutex_unlock(&c->zip_gate_mutex) == 0);
    (void)arcx_plat_atomic_u32_inc_seq(&c->zip_gate_seq);
    CHECK(arcx_coord_end_commit(c, &p, NULL) == ARCX_COORD_CTRL_OK);
    arcx_plat_atomic_u32_inc_seq(&g.release);

    int wrc = -1;
    CHECK(test_thread_join(&wt, &wrc) == 0 && wrc == 0);
    arcx_coord_set_pause_hook_for_test(NULL, NULL);

    CHECK(wa.rc == ARCX_COORD_STATUS_INTERNAL);
    CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_POISONED);
    CHECK(arcx_coord_get_zip_gate_waiters_for_test(c) == 0u); /* Must NOT wrap to UINT32_MAX */
}

int main(void) {
    arcx_plat_atomic_u32_init(&g_failures, 0u);
    test_zip_gate_normal_and_contention();
    test_zip_gate_overflow_and_corruption();
    test_zip_gate_unlock_faults();
    test_zip_gate_clock_fault_retains_waiters();
    test_zip_gate_underflow_guard();
    clear_all_hooks();

    uint32_t fails = arcx_plat_atomic_u32_load_seq(&g_failures);
    if (fails != 0u) {
        fprintf(stderr, "test_coord_zip_gate FAILED: %u assertion(s)\n", fails);
        return 1;
    }
    printf("test_coord_zip_gate PASS\n");
    return 0;
}
