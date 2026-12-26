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
#define TEST_SLOTS_CAP   8u

static arcx_plat_atomic_u32 g_failures;
static arcx_backend_coordinator g_coord_pool[TEST_POOL_CAP];
static arcx_coord_in_flight_slot g_slots_pool[TEST_POOL_CAP][TEST_SLOTS_CAP];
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
        if (now == 0u || now < start || (now - start) / UINT64_C(1000000) >= timeout_ms) {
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
    uint32_t idx = g_pool_used++;
    arcx_backend_coordinator *c = &g_coord_pool[idx];
    memset(c, 0, sizeof(*c));
    memset(g_slots_pool[idx], 0, sizeof(g_slots_pool[idx]));

    arcx_plat_atomic_u32_init(&c->coord_ctrl, ARCX_COORD_PACK(ARCX_COORD_UNINIT, 0u));
    arcx_plat_atomic_u32_init(&c->sf_budget_seq, 0u);
    arcx_plat_atomic_u32_init(&c->zip_gate_seq, 0u);
    arcx_plat_atomic_u32_init(&c->drain_seq, 0u);
    arcx_plat_atomic_u32_init(&c->quarantine_reason, (uint32_t)ARCX_COORD_QREASON_NONE);
    init_test_cnt_atomics(&c->test_cnt);

    c->in_flight_slots = g_slots_pool[idx];
    c->in_flight_cap = TEST_SLOTS_CAP;

    CHECK(arcx_plat_mutex_init(&c->cache_mutex) == ARCX_PLAT_INIT_OK);
    CHECK(arcx_plat_mutex_init(&c->zip_gate_mutex) == ARCX_PLAT_INIT_OK);
    c->cache_life = ARCX_MUTEX_LIFE_LIVE;
    c->zip_gate_life = ARCX_MUTEX_LIFE_LIVE;
    CHECK(arcx_coord_init_activate(c) == ARCX_COORD_CTRL_OK);
    return c;
}

static arcx_context *make_ctx(uint64_t max_elapsed_ms) {
    arcx_context_options opts;
    arcx_error *err = NULL;
    if (arcx_context_options_init(&opts, (uint32_t)sizeof(opts), &err) != ARCX_STATUS_OK) {
        arcx_error_free(err);
        return NULL;
    }
    opts.limits.max_elapsed_ms = max_elapsed_ms;
    arcx_context *ctx = arcx_context_create(&opts, &err);
    if (ctx == NULL) {
        arcx_error_free(err);
    }
    return ctx;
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

/* Dual pause gate: single hook installed BEFORE spawning worker thread (IR-L-04). */
typedef struct dual_pause_gate {
    pause_gate first;
    pause_gate second;
} dual_pause_gate;

static void dual_pause_gate_init(
    dual_pause_gate *dg,
    arcx_backend_coordinator *c,
    arcx_coord_pause_point p1,
    arcx_coord_pause_point p2
) {
    pause_gate_init(&dg->first, c, p1);
    pause_gate_init(&dg->second, c, p2);
}

static void dual_pause_gate_cb(
    arcx_coord_pause_point point,
    arcx_backend_coordinator *c,
    void *user_data
) {
    dual_pause_gate *dg = (dual_pause_gate *)user_data;
    pause_gate_cb(point, c, &dg->first);
    pause_gate_cb(point, c, &dg->second);
}

/* Thread-scoped clock hook */
typedef struct tclock {
    arcx_plat_atomic_u32 jump;
    arcx_plat_atomic_u32 fail;
    uint64_t base_ns;
    uint64_t jump_ns;
} tclock;

static uint64_t tclock_cb(void *user_data) {
    tclock *ck = (tclock *)user_data;
    if (arcx_plat_atomic_u32_load_seq(&ck->fail) != 0u) {
        return 0u;
    }
    if (arcx_plat_atomic_u32_load_seq(&ck->jump) != 0u) {
        return ck->base_ns + ck->jump_ns;
    }
    return ck->base_ns;
}

/* Platform fault hook */
static arcx_plat_atomic_u32 g_sleep_fault;
static arcx_plat_atomic_u32 g_unlock_fault;

static int waiter_pf_cb(arcx_plat_sync_fault_op op, uint32_t call_ordinal, int *out_err) {
    (void)call_ordinal;
    if (op == ARCX_PLAT_FAULT_WAIT_SLICE && arcx_plat_atomic_u32_load_seq(&g_sleep_fault) != 0u) {
        *out_err = EINVAL;
        return 1;
    }
    if (op == ARCX_PLAT_FAULT_MUTEX_UNLOCK && arcx_plat_atomic_u32_load_seq(&g_unlock_fault) != 0u) {
        *out_err = EPERM;
        return 1;
    }
    return 0;
}

typedef struct w_arg {
    arcx_backend_coordinator *c;
    arcx_context *ctx;
    uint64_t start_ns;
    uint32_t wait_ms;
    tclock *ck;
    int release_on_ok;
    arcx_coord_status rc;
} w_arg;

static int waiter_fn(void *arg) {
    w_arg *a = (w_arg *)arg;
    if (a->ck != NULL) {
        arcx_coord_set_thread_clock_hook_for_test(tclock_cb, a->ck);
    }
    a->rc = arcx_coord_zip_gate_acquire(a->c, a->ctx, a->start_ns, a->wait_ms);
    if (a->release_on_ok && a->rc == ARCX_COORD_STATUS_OK) {
        (void)arcx_coord_zip_gate_release(a->c);
    }
    arcx_coord_set_thread_clock_hook_for_test(NULL, NULL);
    return 0;
}

/* ==========================================================================
 * 1. T-SYNC-13-SD-W1 (incl. V11-M-01)
 * ========================================================================== */
static void test_w1_and_v11_m01(void) {
    clear_all_hooks();

    /* V11-M-01: timed opt_ctx entering after > 5s MUST NOT prematurely time out */
    {
        arcx_backend_coordinator *c = alloc_coord();
        arcx_context *ctx = make_ctx(UINT64_C(30000));
        CHECK(ctx != NULL);

        uint64_t t0 = UINT64_C(1000) * UINT64_C(1000000);
        tclock ck;
        arcx_plat_atomic_u32_init(&ck.jump, 0u);
        arcx_plat_atomic_u32_init(&ck.fail, 0u);
        ck.base_ns = t0 + UINT64_C(6000) * UINT64_C(1000000); /* 6s after start_ns */
        ck.jump_ns = 0u;

        arcx_coord_set_thread_clock_hook_for_test(tclock_cb, &ck);
        CHECK(arcx_coord_zip_gate_acquire(c, ctx, t0, ARCX_COORD_LOCK_MAX_WAIT_MS) ==
              ARCX_COORD_STATUS_OK);
        arcx_coord_set_thread_clock_hook_for_test(NULL, NULL);

        CHECK(arcx_coord_zip_gate_release(c) == ARCX_COORD_STATUS_OK);
        arcx_context_destroy(ctx);
        CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_OK);
    }

    /* W1a: cancel at REGISTERED_BEFORE_FIRST_SLEEP */
    {
        arcx_backend_coordinator *c = alloc_coord();
        CHECK(arcx_coord_zip_gate_acquire(c, NULL, 0u, 1000u) == ARCX_COORD_STATUS_OK);

        pause_gate g;
        pause_gate_init(&g, c, ARCX_COORD_PAUSE_REGISTERED_BEFORE_FIRST_SLEEP);
        arcx_coord_set_pause_hook_for_test(pause_gate_cb, &g);

        arcx_context *ctx = make_ctx(0u);
        CHECK(ctx != NULL);
        w_arg wa;
        memset(&wa, 0, sizeof(wa));
        wa.c = c;
        wa.ctx = ctx;
        wa.wait_ms = ARCX_COORD_LOCK_MAX_WAIT_MS;
        test_thread wt;
        CHECK(test_thread_start(&wt, waiter_fn, &wa) == 0);
        CHECK(wait_flag_until_nonzero(&g.hit, TEST_WATCHDOG_MS) == 1);

        uint32_t sf0 = 0u, zg0 = 0u, d0 = 0u;
        arcx_coord_get_seq_values_for_test(c, &sf0, &zg0, &d0);
        CHECK(arcx_coord_get_zip_gate_waiters_for_test(c) == 1u);

        arcx_context_request_cancel(ctx);
        arcx_plat_atomic_u32_inc_seq(&g.release);
        int wrc = -1;
        CHECK(test_thread_join(&wt, &wrc) == 0 && wrc == 0);
        arcx_coord_set_pause_hook_for_test(NULL, NULL);

        CHECK(wa.rc == ARCX_COORD_STATUS_CANCELLED);
        CHECK(arcx_coord_get_zip_gate_waiters_for_test(c) == 0u);
        uint32_t sf1 = 0u, zg1 = 0u, d1 = 0u;
        arcx_coord_get_seq_values_for_test(c, &sf1, &zg1, &d1);
        CHECK(d1 != d0);
        arcx_context_destroy(ctx);
        CHECK(arcx_coord_zip_gate_release(c) == ARCX_COORD_STATUS_OK);
        CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_OK);
    }

    /* W1b: cancel mid-sleep (WAITER_SLEEPING_NO_PERMIT) */
    {
        arcx_backend_coordinator *c = alloc_coord();
        CHECK(arcx_coord_zip_gate_acquire(c, NULL, 0u, 1000u) == ARCX_COORD_STATUS_OK);
        pause_gate g;
        pause_gate_init(&g, c, ARCX_COORD_PAUSE_WAITER_SLEEPING_NO_PERMIT);
        arcx_coord_set_pause_hook_for_test(pause_gate_cb, &g);

        arcx_context *ctx = make_ctx(0u);
        w_arg wa;
        memset(&wa, 0, sizeof(wa));
        wa.c = c;
        wa.ctx = ctx;
        wa.wait_ms = ARCX_COORD_LOCK_MAX_WAIT_MS;
        test_thread wt;
        CHECK(test_thread_start(&wt, waiter_fn, &wa) == 0);
        CHECK(wait_flag_until_nonzero(&g.hit, TEST_WATCHDOG_MS) == 1);

        arcx_context_request_cancel(ctx);
        arcx_plat_atomic_u32_inc_seq(&g.release);
        int wrc = -1;
        CHECK(test_thread_join(&wt, &wrc) == 0 && wrc == 0);
        arcx_coord_set_pause_hook_for_test(NULL, NULL);

        CHECK(wa.rc == ARCX_COORD_STATUS_CANCELLED);
        CHECK(arcx_coord_get_zip_gate_waiters_for_test(c) == 0u);
        arcx_context_destroy(ctx);
        CHECK(arcx_coord_zip_gate_release(c) == ARCX_COORD_STATUS_OK);
        CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_OK);
    }

    /* W1c: thread-scoped deadline expiry via thread_clock_hook */
    {
        arcx_backend_coordinator *c = alloc_coord();
        CHECK(arcx_coord_zip_gate_acquire(c, NULL, 0u, 1000u) == ARCX_COORD_STATUS_OK);
        pause_gate g;
        pause_gate_init(&g, c, ARCX_COORD_PAUSE_WAITER_SLEEPING_NO_PERMIT);
        arcx_coord_set_pause_hook_for_test(pause_gate_cb, &g);

        uint64_t t0 = UINT64_C(2000) * UINT64_C(1000000);
        tclock ck;
        arcx_plat_atomic_u32_init(&ck.jump, 0u);
        arcx_plat_atomic_u32_init(&ck.fail, 0u);
        ck.base_ns = t0;
        ck.jump_ns = UINT64_C(6000) * UINT64_C(1000000);

        w_arg wa;
        memset(&wa, 0, sizeof(wa));
        wa.c = c;
        wa.start_ns = t0;
        wa.wait_ms = ARCX_COORD_LOCK_MAX_WAIT_MS;
        wa.ck = &ck;
        test_thread wt;
        CHECK(test_thread_start(&wt, waiter_fn, &wa) == 0);
        CHECK(wait_flag_until_nonzero(&g.hit, TEST_WATCHDOG_MS) == 1);

        arcx_plat_atomic_u32_inc_seq(&ck.jump);
        arcx_plat_atomic_u32_inc_seq(&g.release);
        int wrc = -1;
        CHECK(test_thread_join(&wt, &wrc) == 0 && wrc == 0);
        arcx_coord_set_pause_hook_for_test(NULL, NULL);

        CHECK(wa.rc == ARCX_COORD_STATUS_RESOURCE_LIMIT);
        CHECK(arcx_coord_get_zip_gate_waiters_for_test(c) == 0u);
        CHECK(arcx_coord_zip_gate_release(c) == ARCX_COORD_STATUS_OK);
        CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_OK);
    }

    /* W1d: DRAINING mid-sleep -> cleanup_waiter -> DESTROYED */
    {
        arcx_backend_coordinator *c = alloc_coord();
        CHECK(arcx_coord_zip_gate_acquire(c, NULL, 0u, 1000u) == ARCX_COORD_STATUS_OK);
        pause_gate g;
        pause_gate_init(&g, c, ARCX_COORD_PAUSE_WAITER_SLEEPING_NO_PERMIT);
        arcx_coord_set_pause_hook_for_test(pause_gate_cb, &g);

        w_arg wa;
        memset(&wa, 0, sizeof(wa));
        wa.c = c;
        wa.wait_ms = ARCX_COORD_LOCK_MAX_WAIT_MS;
        test_thread wt;
        CHECK(test_thread_start(&wt, waiter_fn, &wa) == 0);
        CHECK(wait_flag_until_nonzero(&g.hit, TEST_WATCHDOG_MS) == 1);

        CHECK(arcx_coord_zip_gate_release(c) == ARCX_COORD_STATUS_OK);
        CHECK(arcx_coord_begin_drain(c) == ARCX_COORD_CTRL_OK);
        arcx_plat_atomic_u32_inc_seq(&g.release);
        int wrc = -1;
        CHECK(test_thread_join(&wt, &wrc) == 0 && wrc == 0);
        arcx_coord_set_pause_hook_for_test(NULL, NULL);

        CHECK(wa.rc == ARCX_COORD_STATUS_INTERNAL);
        CHECK(arcx_coord_get_zip_gate_waiters_for_test(c) == 0u);
        /* Shutdown finishes cleanly to DESTROYED */
        CHECK(arcx_coord_begin_finalize(c) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_plat_mutex_destroy(&c->cache_mutex) == 0);
        CHECK(arcx_plat_mutex_destroy(&c->zip_gate_mutex) == 0);
        c->cache_life = ARCX_MUTEX_LIFE_DESTROYED;
        c->zip_gate_life = ARCX_MUTEX_LIFE_DESTROYED;
        CHECK(arcx_coord_finish_finalize(c, 1) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_DESTROYED);
    }

    /* W1e: ERR_BUSY_TIMEOUT on retry lock_or_poison -> cleanup_waiter -> DESTROYED */
    {
        arcx_backend_coordinator *c = alloc_coord();
        CHECK(arcx_coord_zip_gate_acquire(c, NULL, 0u, 1000u) == ARCX_COORD_STATUS_OK);
        dual_pause_gate dg;
        dual_pause_gate_init(
            &dg,
            c,
            ARCX_COORD_PAUSE_WAITER_SLEEPING_NO_PERMIT,
            ARCX_COORD_PAUSE_BEFORE_WAITER_CLEANUP_COMMIT
        );
        arcx_coord_set_pause_hook_for_test(dual_pause_gate_cb, &dg);

        w_arg wa;
        memset(&wa, 0, sizeof(wa));
        wa.c = c;
        wa.wait_ms = 50u;
        test_thread wt;
        CHECK(test_thread_start(&wt, waiter_fn, &wa) == 0);
        CHECK(wait_flag_until_nonzero(&dg.first.hit, TEST_WATCHDOG_MS) == 1);

        /* Hold zip_gate_mutex until waiter times out and hits cleanup_waiter:, then unlock! */
        CHECK(arcx_plat_mutex_trylock(&c->zip_gate_mutex) == ARCX_PLAT_TRYLOCK_ACQUIRED);
        arcx_plat_atomic_u32_inc_seq(&dg.first.release);
        CHECK(wait_flag_until_nonzero(&dg.second.hit, TEST_WATCHDOG_MS) == 1);
        CHECK(arcx_plat_mutex_unlock(&c->zip_gate_mutex) == 0);
        arcx_plat_atomic_u32_inc_seq(&dg.second.release);
        int wrc = -1;
        CHECK(test_thread_join(&wt, &wrc) == 0 && wrc == 0);
        arcx_coord_set_pause_hook_for_test(NULL, NULL);

        CHECK(wa.rc == ARCX_COORD_STATUS_RESOURCE_LIMIT);
        CHECK(arcx_coord_get_zip_gate_waiters_for_test(c) == 0u);
        CHECK(arcx_coord_zip_gate_release(c) == ARCX_COORD_STATUS_OK);
        CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_OK);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_DESTROYED);
    }
}

/* ==========================================================================
 * 2. T-SYNC-13-SD-W2, W3, Q5
 * ========================================================================== */
static void test_w2_w3_q5(void) {
    clear_all_hooks();

    /* W2: 8 concurrent mixed waiters + Shutdown -> waiters == 0, commits == 0, DESTROYED */
    {
        arcx_backend_coordinator *c = alloc_coord();
        CHECK(arcx_coord_zip_gate_acquire(c, NULL, 0u, 1000u) == ARCX_COORD_STATUS_OK);

        arcx_context *ctxs[4];
        w_arg args[8];
        test_thread threads[8];
        for (int i = 0; i < 4; i++) {
            ctxs[i] = make_ctx(0u);
            CHECK(ctxs[i] != NULL);
        }
        for (int i = 0; i < 8; i++) {
            memset(&args[i], 0, sizeof(args[i]));
            args[i].c = c;
            args[i].ctx = (i < 4) ? ctxs[i] : NULL;
            args[i].wait_ms = ARCX_COORD_LOCK_MAX_WAIT_MS;
            args[i].release_on_ok = 1;
            CHECK(test_thread_start(&threads[i], waiter_fn, &args[i]) == 0);
        }
        /* IR-L-05: deterministic barrier — wait until ALL 8 waiters are registered. */
        int all_registered = 0;
        uint64_t start = arcx_plat_monotonic_now_ns();
        for (;;) {
            if (arcx_coord_get_zip_gate_waiters_for_test(c) == 8u) {
                all_registered = 1;
                break;
            }
            uint64_t now = arcx_plat_monotonic_now_ns();
            if (now == 0u || now < start || (now - start) / UINT64_C(1000000) >= TEST_WATCHDOG_MS) {
                break;
            }
            arcx_plat_thread_yield();
        }
        CHECK(all_registered == 1);
        for (int i = 0; i < 4; i++) {
            arcx_context_request_cancel(ctxs[i]);
        }
        CHECK(arcx_coord_zip_gate_release(c) == ARCX_COORD_STATUS_OK);
        CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_OK);

        for (int i = 0; i < 8; i++) {
            int wrc = -1;
            CHECK(test_thread_join(&threads[i], &wrc) == 0 && wrc == 0);
        }
        for (int i = 0; i < 4; i++) {
            arcx_context_destroy(ctxs[i]);
        }
        CHECK(arcx_coord_get_zip_gate_waiters_for_test(c) == 0u);
        CHECK(arcx_coord_get_commits_for_test(c) == 0u);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_DESTROYED);
    }

    /* W3: BEFORE_WAITER_CLEANUP_COMMIT with QUARANTINED -> retained waiters, 0 post-wake deltas */
    {
        arcx_backend_coordinator *c = alloc_coord();
        CHECK(arcx_coord_zip_gate_acquire(c, NULL, 0u, 1000u) == ARCX_COORD_STATUS_OK);

        dual_pause_gate dg;
        dual_pause_gate_init(
            &dg,
            c,
            ARCX_COORD_PAUSE_REGISTERED_BEFORE_FIRST_SLEEP,
            ARCX_COORD_PAUSE_BEFORE_WAITER_CLEANUP_COMMIT
        );
        arcx_coord_set_pause_hook_for_test(dual_pause_gate_cb, &dg);

        arcx_context *ctx = make_ctx(0u);
        w_arg wa;
        memset(&wa, 0, sizeof(wa));
        wa.c = c;
        wa.ctx = ctx;
        wa.wait_ms = ARCX_COORD_LOCK_MAX_WAIT_MS;

        test_thread wt;
        CHECK(test_thread_start(&wt, waiter_fn, &wa) == 0);
        CHECK(wait_flag_until_nonzero(&dg.first.hit, TEST_WATCHDOG_MS) == 1);

        arcx_context_request_cancel(ctx);
        arcx_plat_atomic_u32_inc_seq(&dg.first.release);
        CHECK(wait_flag_until_nonzero(&dg.second.hit, TEST_WATCHDOG_MS) == 1);

        arcx_coord_reset_waiter_deltas_for_test(c);
        CHECK(arcx_coord_begin_drain(c) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_latch_quarantine_reason(c, ARCX_COORD_QREASON_SHUTDOWN_TIMEOUT) ==
              ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_try_quarantine(c) == ARCX_COORD_CTRL_OK);

        arcx_plat_atomic_u32_inc_seq(&dg.second.release);
        int wrc = -1;
        CHECK(test_thread_join(&wt, &wrc) == 0 && wrc == 0);
        arcx_coord_set_pause_hook_for_test(NULL, NULL);

        CHECK(wa.rc == ARCX_COORD_STATUS_INTERNAL);
        CHECK(arcx_coord_get_zip_gate_waiters_for_test(c) == 1u);
        arcx_coord_test_counters cnt;
        arcx_coord_get_test_counters_for_test(c, &cnt);
        CHECK(cnt.waiter_begin_commit_ok == 0u);
        CHECK(cnt.waiter_lock_attempts == 0u);
        CHECK(cnt.waiter_end_commit_calls == 0u);
        CHECK(cnt.waiter_shared_writes == 0u);
        arcx_context_destroy(ctx);
    }

    /* W3b: BEFORE_WAITER_CLEANUP_COMMIT with POISONING -> retained waiters, 0 post-wake deltas */
    {
        arcx_backend_coordinator *c = alloc_coord();
        CHECK(arcx_coord_zip_gate_acquire(c, NULL, 0u, 1000u) == ARCX_COORD_STATUS_OK);

        dual_pause_gate dg;
        dual_pause_gate_init(
            &dg,
            c,
            ARCX_COORD_PAUSE_REGISTERED_BEFORE_FIRST_SLEEP,
            ARCX_COORD_PAUSE_BEFORE_WAITER_CLEANUP_COMMIT
        );
        arcx_coord_set_pause_hook_for_test(dual_pause_gate_cb, &dg);

        arcx_context *ctx = make_ctx(0u);
        w_arg wa;
        memset(&wa, 0, sizeof(wa));
        wa.c = c;
        wa.ctx = ctx;
        wa.wait_ms = ARCX_COORD_LOCK_MAX_WAIT_MS;

        test_thread wt;
        CHECK(test_thread_start(&wt, waiter_fn, &wa) == 0);
        CHECK(wait_flag_until_nonzero(&dg.first.hit, TEST_WATCHDOG_MS) == 1);

        arcx_context_request_cancel(ctx);
        arcx_plat_atomic_u32_inc_seq(&dg.first.release);
        CHECK(wait_flag_until_nonzero(&dg.second.hit, TEST_WATCHDOG_MS) == 1);

        arcx_coord_reset_waiter_deltas_for_test(c);
        arcx_coord_commit_permit hold = ARCX_COORD_COMMIT_PERMIT_INIT;
        CHECK(arcx_coord_begin_commit(c, 0, &hold) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_latch_poison(c) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_POISONING);

        arcx_plat_atomic_u32_inc_seq(&dg.second.release);
        int wrc = -1;
        CHECK(test_thread_join(&wt, &wrc) == 0 && wrc == 0);
        arcx_coord_set_pause_hook_for_test(NULL, NULL);

        CHECK(wa.rc == ARCX_COORD_STATUS_INTERNAL);
        CHECK(arcx_coord_get_zip_gate_waiters_for_test(c) == 1u);
        arcx_coord_test_counters cnt;
        arcx_coord_get_test_counters_for_test(c, &cnt);
        CHECK(cnt.waiter_begin_commit_ok == 0u);
        CHECK(cnt.waiter_lock_attempts == 0u);
        CHECK(cnt.waiter_end_commit_calls == 0u);
        CHECK(cnt.waiter_shared_writes == 0u);
        CHECK(arcx_coord_end_commit(c, &hold, NULL) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_POISONED);
        arcx_context_destroy(ctx);
    }

    /* Q5b: BEFORE_WAITER_REACQUIRE_COMMIT + QUARANTINED -> delta counters 0, waiters retained */
    {
        arcx_backend_coordinator *c = alloc_coord();
        CHECK(arcx_coord_zip_gate_acquire(c, NULL, 0u, 1000u) == ARCX_COORD_STATUS_OK);

        pause_gate g;
        pause_gate_init(&g, c, ARCX_COORD_PAUSE_BEFORE_WAITER_REACQUIRE_COMMIT);
        arcx_coord_set_pause_hook_for_test(pause_gate_cb, &g);

        w_arg wa;
        memset(&wa, 0, sizeof(wa));
        wa.c = c;
        wa.wait_ms = ARCX_COORD_LOCK_MAX_WAIT_MS;
        test_thread wt;
        CHECK(test_thread_start(&wt, waiter_fn, &wa) == 0);
        CHECK(wait_flag_until_nonzero(&g.hit, TEST_WATCHDOG_MS) == 1);

        arcx_coord_reset_waiter_deltas_for_test(c);
        CHECK(arcx_coord_begin_drain(c) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_latch_quarantine_reason(c, ARCX_COORD_QREASON_SHUTDOWN_TIMEOUT) ==
              ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_try_quarantine(c) == ARCX_COORD_CTRL_OK);

        arcx_plat_atomic_u32_inc_seq(&g.release);
        int wrc = -1;
        CHECK(test_thread_join(&wt, &wrc) == 0 && wrc == 0);
        arcx_coord_set_pause_hook_for_test(NULL, NULL);

        CHECK(wa.rc == ARCX_COORD_STATUS_INTERNAL);
        CHECK(arcx_coord_get_zip_gate_waiters_for_test(c) == 1u);
        arcx_coord_test_counters cnt;
        arcx_coord_get_test_counters_for_test(c, &cnt);
        CHECK(cnt.waiter_begin_commit_ok == 0u);
        CHECK(cnt.waiter_lock_attempts == 0u);
        CHECK(cnt.waiter_end_commit_calls == 0u);
        CHECK(cnt.waiter_shared_writes == 0u);
    }

    /* Q5: WAITER_SLEEPING_NO_PERMIT + QUARANTINED -> delta counters 0, waiters retained */
    {
        arcx_backend_coordinator *c = alloc_coord();
        CHECK(arcx_coord_zip_gate_acquire(c, NULL, 0u, 1000u) == ARCX_COORD_STATUS_OK);

        pause_gate g;
        pause_gate_init(&g, c, ARCX_COORD_PAUSE_WAITER_SLEEPING_NO_PERMIT);
        arcx_coord_set_pause_hook_for_test(pause_gate_cb, &g);

        w_arg wa;
        memset(&wa, 0, sizeof(wa));
        wa.c = c;
        wa.wait_ms = ARCX_COORD_LOCK_MAX_WAIT_MS;
        test_thread wt;
        CHECK(test_thread_start(&wt, waiter_fn, &wa) == 0);
        CHECK(wait_flag_until_nonzero(&g.hit, TEST_WATCHDOG_MS) == 1);

        arcx_coord_reset_waiter_deltas_for_test(c);
        CHECK(arcx_coord_begin_drain(c) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_latch_quarantine_reason(c, ARCX_COORD_QREASON_SHUTDOWN_TIMEOUT) ==
              ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_try_quarantine(c) == ARCX_COORD_CTRL_OK);

        arcx_plat_atomic_u32_inc_seq(&g.release);
        int wrc = -1;
        CHECK(test_thread_join(&wt, &wrc) == 0 && wrc == 0);
        arcx_coord_set_pause_hook_for_test(NULL, NULL);

        CHECK(wa.rc == ARCX_COORD_STATUS_INTERNAL);
        CHECK(arcx_coord_get_zip_gate_waiters_for_test(c) == 1u);
        arcx_coord_test_counters cnt;
        arcx_coord_get_test_counters_for_test(c, &cnt);
        CHECK(cnt.waiter_begin_commit_ok == 0u);
        CHECK(cnt.waiter_lock_attempts == 0u);
        CHECK(cnt.waiter_end_commit_calls == 0u);
        CHECK(cnt.waiter_shared_writes == 0u);
    }
}

/* ==========================================================================
 * 3. arcx_coord_sf_budget_wait_step
 * ========================================================================== */
static void test_sf_budget_wait_step(void) {
    clear_all_hooks();
    arcx_backend_coordinator *c = alloc_coord();
    int changed = 99;

    /* Prechecks */
    CHECK(arcx_coord_sf_budget_wait_step(NULL, 0u, NULL, 0u, 1u, &changed) ==
          ARCX_COORD_STATUS_INVALID_ARG);
    CHECK(changed == 0);
    CHECK(arcx_coord_sf_budget_wait_step(c, 0u, NULL, 0u, 1u, NULL) ==
          ARCX_COORD_STATUS_INVALID_ARG);
    changed = 1;
    CHECK(arcx_coord_sf_budget_wait_step(c, 0u, NULL, 0u, ARCX_COORD_WAIT_SLICE_MAX_MS + 1u, &changed) ==
          ARCX_COORD_STATUS_INVALID_ARG);
    CHECK(changed == 0);

    /* Wraparound seq change UINT32_MAX -> 0 detected via != */
    arcx_coord_seed_state s;
    memset(&s, 0, sizeof(s));
    s.set_seqs = 1u;
    s.sf_budget_seq = 0u;
    arcx_coord_seed_state_for_test(c, &s);
    changed = 0;
    CHECK(arcx_coord_sf_budget_wait_step(c, UINT32_MAX, NULL, 0u, 0u, &changed) ==
          ARCX_COORD_STATUS_OK);
    CHECK(changed == 1);

    /* Same seq -> changed == 0 */
    changed = 1;
    CHECK(arcx_coord_sf_budget_wait_step(c, 0u, NULL, 0u, 0u, &changed) ==
          ARCX_COORD_STATUS_OK);
    CHECK(changed == 0);

    /* Cancel > CTX-C1 > deadline */
    {
        arcx_context *ctx = make_ctx(50u);
        CHECK(ctx != NULL);
        changed = 1;
        CHECK(arcx_coord_sf_budget_wait_step(c, 0u, ctx, 0u, 0u, &changed) ==
              ARCX_COORD_STATUS_INTERNAL);
        CHECK(changed == 0);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_ACTIVE);

        arcx_context_request_cancel(ctx);
        changed = 1;
        CHECK(arcx_coord_sf_budget_wait_step(c, 0u, ctx, 0u, 0u, &changed) ==
              ARCX_COORD_STATUS_CANCELLED);
        CHECK(changed == 0);
        arcx_context_destroy(ctx);
    }

    /* wait_slice_ms fault -> latch_poison, INTERNAL */
    {
        arcx_backend_coordinator *cs = alloc_coord();
        arcx_plat_atomic_u32_init(&g_sleep_fault, 1u);
        arcx_plat_atomic_u32_init(&g_unlock_fault, 0u);
        arcx_plat_set_sync_fault_hook_for_test(waiter_pf_cb);
        changed = 1;
        CHECK(arcx_coord_sf_budget_wait_step(cs, 0u, NULL, 0u, 1u, &changed) ==
              ARCX_COORD_STATUS_INTERNAL);
        CHECK(changed == 0);
        CHECK(arcx_coord_get_state_for_test(cs) == ARCX_COORD_POISONED);
        arcx_plat_atomic_u32_init(&g_sleep_fault, 0u);
        arcx_plat_set_sync_fault_hook_for_test(NULL);
    }

    /* DRAINING / POISONED post-sleep -> INTERNAL */
    CHECK(arcx_coord_begin_drain(c) == ARCX_COORD_CTRL_OK);
    changed = 1;
    CHECK(arcx_coord_sf_budget_wait_step(c, 0u, NULL, 0u, 0u, &changed) ==
          ARCX_COORD_STATUS_INTERNAL);
    CHECK(changed == 0);
    /* Already in DRAINING: Shutdown reports BUSY, then finalize cleanly. */
    CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_BUSY);
    CHECK(arcx_coord_begin_finalize(c) == ARCX_COORD_CTRL_OK);
    CHECK(arcx_plat_mutex_destroy(&c->cache_mutex) == 0);
    CHECK(arcx_plat_mutex_destroy(&c->zip_gate_mutex) == 0);
    c->cache_life = ARCX_MUTEX_LIFE_DESTROYED;
    c->zip_gate_life = ARCX_MUTEX_LIFE_DESTROYED;
    CHECK(arcx_coord_finish_finalize(c, 1) == ARCX_COORD_CTRL_OK);
}

/* ==========================================================================
 * 4. arcx_coord_in_flight_release (V1E-H-04)
 * ========================================================================== */
static void test_in_flight_release(void) {
    clear_all_hooks();

    CHECK(arcx_coord_in_flight_release(NULL, 1u, 1u) == ARCX_COORD_STATUS_INVALID_ARG);

    /* Normal decrement + drain_seq + stale-epoch no-op + duplicate release no-op */
    {
        arcx_backend_coordinator *c = alloc_coord();
        arcx_coord_in_flight_slot slot;
        memset(&slot, 0, sizeof(slot));
        slot.cache_key_hash = UINT64_C(0xABCD);
        slot.start_epoch = UINT64_C(7);
        slot.in_use = 1u;
        arcx_coord_seed_state s;
        memset(&s, 0, sizeof(s));
        s.set_cache_domain = 1u;
        s.in_flight_count = 1u;
        s.seed_slot_count = 1u;
        s.seed_slots = &slot;
        arcx_coord_seed_state_for_test(c, &s);

        uint32_t sf0 = 0u, zg0 = 0u, d0 = 0u;
        arcx_coord_get_seq_values_for_test(c, &sf0, &zg0, &d0);

        /* Stale epoch -> no-op OK, no inc_seq */
        CHECK(arcx_coord_in_flight_release(c, UINT64_C(0xABCD), UINT64_C(6)) ==
              ARCX_COORD_STATUS_OK);
        uint32_t sf1 = 0u, zg1 = 0u, d1 = 0u;
        arcx_coord_get_seq_values_for_test(c, &sf1, &zg1, &d1);
        CHECK(sf1 == sf0 && d1 == d0);

        /* Matching release -> clears slot, decrements count to 0, increments sf & drain_seq */
        CHECK(arcx_coord_in_flight_release(c, UINT64_C(0xABCD), UINT64_C(7)) ==
              ARCX_COORD_STATUS_OK);
        uint32_t sf2 = 0u, zg2 = 0u, d2 = 0u;
        arcx_coord_get_seq_values_for_test(c, &sf2, &zg2, &d2);
        CHECK(sf2 != sf1 && d2 != d1);
        CHECK(c->in_flight_count == 0u && c->in_flight_slots[0].in_use == 0u);

        /* Duplicate release -> no-op OK */
        CHECK(arcx_coord_in_flight_release(c, UINT64_C(0xABCD), UINT64_C(7)) ==
              ARCX_COORD_STATUS_OK);
        uint32_t sf3 = 0u, zg3 = 0u, d3 = 0u;
        arcx_coord_get_seq_values_for_test(c, &sf3, &zg3, &d3);
        CHECK(sf3 == sf2 && d3 == d2);

        CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_OK);
    }

    /* cap == 0 && count == 0 -> no-op OK */
    {
        arcx_backend_coordinator *c = alloc_coord();
        c->in_flight_slots = NULL;
        c->in_flight_cap = 0u;
        c->in_flight_count = 0u;
        CHECK(arcx_coord_in_flight_release(c, 1u, 1u) == ARCX_COORD_STATUS_OK);
        CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_OK);
    }

    /* slots == NULL && cap > 0 -> corruption fail-closed, latch_poison */
    {
        arcx_backend_coordinator *c = alloc_coord();
        c->in_flight_slots = NULL;
        c->in_flight_cap = 4u;
        CHECK(arcx_coord_in_flight_release(c, 1u, 1u) == ARCX_COORD_STATUS_INTERNAL);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_POISONED);
    }

    /* cap == 0 && count > 0 -> corruption fail-closed, latch_poison */
    {
        arcx_backend_coordinator *c = alloc_coord();
        c->in_flight_slots = NULL;
        c->in_flight_cap = 0u;
        c->in_flight_count = 1u;
        CHECK(arcx_coord_in_flight_release(c, 1u, 1u) == ARCX_COORD_STATUS_INTERNAL);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_POISONED);
    }

    /* count == 0 with matching slot -> corruption fail-closed, latch_poison */
    {
        arcx_backend_coordinator *c = alloc_coord();
        arcx_coord_in_flight_slot slot;
        memset(&slot, 0, sizeof(slot));
        slot.cache_key_hash = UINT64_C(0x99);
        slot.start_epoch = UINT64_C(3);
        slot.in_use = 1u;
        arcx_coord_seed_state s;
        memset(&s, 0, sizeof(s));
        s.set_cache_domain = 1u;
        s.in_flight_count = 0u;
        s.seed_slot_count = 1u;
        s.seed_slots = &slot;
        arcx_coord_seed_state_for_test(c, &s);

        CHECK(arcx_coord_in_flight_release(c, UINT64_C(0x99), UINT64_C(3)) ==
              ARCX_COORD_STATUS_INTERNAL);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_POISONED);
    }

    /* unlock != 0 fault -> latch_poison, INTERNAL */
    {
        arcx_backend_coordinator *c = alloc_coord();
        arcx_plat_atomic_u32_init(&g_sleep_fault, 0u);
        arcx_plat_atomic_u32_init(&g_unlock_fault, 1u);
        arcx_plat_set_sync_fault_hook_for_test(waiter_pf_cb);
        CHECK(arcx_coord_in_flight_release(c, 1u, 1u) == ARCX_COORD_STATUS_INTERNAL);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_POISONED);
        arcx_plat_atomic_u32_init(&g_unlock_fault, 0u);
        arcx_plat_set_sync_fault_hook_for_test(NULL);
        CHECK(arcx_plat_mutex_unlock(&c->cache_mutex) == 0);
    }
}

/* ==========================================================================
 * 5. IR-L-04 / E-M-03: Post-Wake Cancellation Precedence (cancel + deadline)
 * ========================================================================== */
static void test_post_wake_cancel_precedence(void) {
    clear_all_hooks();
    arcx_backend_coordinator *c = alloc_coord();
    CHECK(arcx_coord_zip_gate_acquire(c, NULL, 0u, 1000u) == ARCX_COORD_STATUS_OK);

    tclock ck;
    memset(&ck, 0, sizeof(ck));
    arcx_plat_atomic_u32_init(&ck.jump, 0u);
    arcx_plat_atomic_u32_init(&ck.fail, 0u);
    ck.base_ns = UINT64_C(10000000000);
    ck.jump_ns = UINT64_C(5000000000); /* +5000 ms > cap_ms (1000 ms) & ctx deadline (2000 ms) */

    dual_pause_gate dg;
    dual_pause_gate_init(
        &dg,
        c,
        ARCX_COORD_PAUSE_REGISTERED_BEFORE_FIRST_SLEEP,
        ARCX_COORD_PAUSE_BEFORE_WAITER_REACQUIRE_COMMIT
    );
    arcx_coord_set_pause_hook_for_test(dual_pause_gate_cb, &dg);

    arcx_context *ctx = make_ctx(2000u);
    CHECK(ctx != NULL);
    w_arg wa;
    memset(&wa, 0, sizeof(wa));
    wa.c = c;
    wa.ctx = ctx;
    wa.start_ns = ck.base_ns;
    wa.wait_ms = 1000u;
    wa.ck = &ck;

    test_thread wt;
    CHECK(test_thread_start(&wt, waiter_fn, &wa) == 0);
    /* Step 1: Waiter is registered (0 locks, 0 permits held). Advance zip_gate_seq. */
    CHECK(wait_flag_until_nonzero(&dg.first.hit, TEST_WATCHDOG_MS) == 1);
    CHECK(arcx_coord_zip_gate_release(c) == ARCX_COORD_STATUS_OK);
    arcx_plat_atomic_u32_inc_seq(&dg.first.release);

    /* Step 2: Waiter slept and is paused just before re-acquiring permit to observe seq change. */
    CHECK(wait_flag_until_nonzero(&dg.second.hit, TEST_WATCHDOG_MS) == 1);
    /* Simultaneously trigger BOTH cancellation and deadline expiration before post-wake check. */
    arcx_plat_atomic_u32_inc_seq(&ck.jump);
    arcx_context_request_cancel(ctx);
    arcx_plat_atomic_u32_inc_seq(&dg.second.release);

    int wrc = -1;
    CHECK(test_thread_join(&wt, &wrc) == 0 && wrc == 0);
    arcx_coord_set_pause_hook_for_test(NULL, NULL);

    /* T-CTX-10 / E-M-03 contract: CANCELLED must strictly beat RESOURCE_LIMIT and OK. */
    CHECK(wa.rc == ARCX_COORD_STATUS_CANCELLED);
    CHECK(arcx_coord_get_zip_gate_waiters_for_test(c) == 0u);
    CHECK(arcx_coord_get_commits_for_test(c) == 0u);
    CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_OK);
    CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_DESTROYED);
    arcx_context_destroy(ctx);
}

int main(void) {
    arcx_plat_atomic_u32_init(&g_failures, 0u);
    test_w1_and_v11_m01();
    test_w2_w3_q5();
    test_sf_budget_wait_step();
    test_in_flight_release();
    test_post_wake_cancel_precedence();
    clear_all_hooks();

    uint32_t fails = arcx_plat_atomic_u32_load_seq(&g_failures);
    if (fails != 0u) {
        fprintf(stderr, "test_coord_waiter FAILED: %u assertion(s)\n", fails);
        return 1;
    }
    printf("test_coord_waiter PASS\n");
    return 0;
}
