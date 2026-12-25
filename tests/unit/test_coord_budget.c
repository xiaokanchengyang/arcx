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

static void seed_ctrl(arcx_backend_coordinator *c, arcx_coord_state st, uint32_t commits) {
    arcx_coord_seed_state s;
    memset(&s, 0, sizeof(s));
    s.set_ctrl = 1u;
    s.state = st;
    s.active_commits = commits;
    arcx_coord_seed_state_for_test(c, &s);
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

static arcx_plat_atomic_u32 g_fault_unlock;

static int unlock_fault_cb(arcx_plat_sync_fault_op op, uint32_t call_ordinal, int *out_err) {
    (void)call_ordinal;
    if (op == ARCX_PLAT_FAULT_MUTEX_UNLOCK &&
        arcx_plat_atomic_u32_load_seq(&g_fault_unlock) != 0u) {
        *out_err = EPERM;
        return 1;
    }
    return 0;
}

static void test_budget_zero_bytes_and_states(void) {
    clear_all_hooks();
    arcx_backend_coordinator *c = alloc_coord();
    int acquired = 99;

    /* NULL arg checks */
    CHECK(arcx_coord_budget_try_reserve(NULL, 0u, NULL, 0u, &acquired) ==
          ARCX_COORD_STATUS_INVALID_ARG);
    CHECK(acquired == 0);
    CHECK(arcx_coord_budget_try_reserve(c, 0u, NULL, 0u, NULL) ==
          ARCX_COORD_STATUS_INVALID_ARG);

    /* bytes == 0 on ACTIVE -> OK, *out_acquired = 1 */
    acquired = 0;
    CHECK(arcx_coord_budget_try_reserve(c, 0u, NULL, 0u, &acquired) == ARCX_COORD_STATUS_OK);
    CHECK(acquired == 1);

    /* bytes == 0 rejected on all non-ACTIVE states (V1E-H-03) */
    const arcx_coord_state non_active[7] = {
        ARCX_COORD_UNINIT,
        ARCX_COORD_DRAINING,
        ARCX_COORD_POISONING,
        ARCX_COORD_POISONED,
        ARCX_COORD_QUARANTINED,
        ARCX_COORD_FINALIZING,
        ARCX_COORD_DESTROYED
    };
    for (size_t i = 0u; i < 7u; i++) {
        seed_ctrl(c, non_active[i], (non_active[i] == ARCX_COORD_POISONING) ? 1u : 0u);
        acquired = 1;
        CHECK(arcx_coord_budget_try_reserve(c, 0u, NULL, 0u, &acquired) != ARCX_COORD_STATUS_OK);
        CHECK(acquired == 0);
    }

    /* opt_ctx cancelled, CTX-C1, and expired deadline on bytes == 0 */
    seed_ctrl(c, ARCX_COORD_ACTIVE, 0u);
    {
        arcx_context *ctx = make_ctx(50u);
        CHECK(ctx != NULL);
        /* CTX-C1: start_ns == 0 with max_elapsed_ms > 0 -> INTERNAL, NO poison */
        acquired = 1;
        CHECK(arcx_coord_budget_try_reserve(c, 0u, ctx, 0u, &acquired) == ARCX_COORD_STATUS_INTERNAL);
        CHECK(acquired == 0);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_ACTIVE);

        /* Expired deadline -> RESOURCE_LIMIT */
        uint64_t now = arcx_plat_monotonic_now_ns();
        CHECK(now > UINT64_C(200) * UINT64_C(1000000));
        uint64_t past = now - UINT64_C(200) * UINT64_C(1000000);
        acquired = 1;
        CHECK(arcx_coord_budget_try_reserve(c, 0u, ctx, past, &acquired) ==
              ARCX_COORD_STATUS_RESOURCE_LIMIT);
        CHECK(acquired == 0);

        /* Cancel beats deadline and CTX-C1 */
        arcx_context_request_cancel(ctx);
        acquired = 1;
        CHECK(arcx_coord_budget_try_reserve(c, 0u, ctx, 0u, &acquired) ==
              ARCX_COORD_STATUS_CANCELLED);
        CHECK(acquired == 0);
        arcx_context_destroy(ctx);
    }

    CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_OK);
}

static void test_budget_caps_overflow_and_release(void) {
    clear_all_hooks();
    arcx_backend_coordinator *c = alloc_coord();
    int acquired = 0;

    /* 16 MiB + 1 rejected with RESOURCE_LIMIT */
    CHECK(arcx_coord_budget_try_reserve(
              c, ARCX_COORD_PROBE_SINGLE_CAP_BYTES + 1u, NULL, 0u, &acquired) ==
          ARCX_COORD_STATUS_RESOURCE_LIMIT);
    CHECK(acquired == 0);

    /* 2 x 16 MiB exact accept; 3rd returns OK with *out_acquired = 0 */
    CHECK(arcx_coord_budget_try_reserve(
              c, ARCX_COORD_PROBE_SINGLE_CAP_BYTES, NULL, 0u, &acquired) ==
          ARCX_COORD_STATUS_OK);
    CHECK(acquired == 1);

    acquired = 0;
    CHECK(arcx_coord_budget_try_reserve(
              c, ARCX_COORD_PROBE_SINGLE_CAP_BYTES, NULL, 0u, &acquired) ==
          ARCX_COORD_STATUS_OK);
    CHECK(acquired == 1);

    acquired = 1;
    CHECK(arcx_coord_budget_try_reserve(
              c, ARCX_COORD_PROBE_SINGLE_CAP_BYTES, NULL, 0u, &acquired) ==
          ARCX_COORD_STATUS_OK);
    CHECK(acquired == 0);

    /* Release 0 is a no-op; releasing 16 MiB keeps drain_seq unchanged until 0 */
    uint32_t sf0 = 0u, zg0 = 0u, d0 = 0u;
    arcx_coord_get_seq_values_for_test(c, &sf0, &zg0, &d0);
    CHECK(arcx_coord_budget_release(c, 0u) == ARCX_COORD_STATUS_OK);
    uint32_t sf1 = 0u, zg1 = 0u, d1 = 0u;
    arcx_coord_get_seq_values_for_test(c, &sf1, &zg1, &d1);
    CHECK(sf1 == sf0 && d1 == d0);

    CHECK(arcx_coord_budget_release(c, ARCX_COORD_PROBE_SINGLE_CAP_BYTES) == ARCX_COORD_STATUS_OK);
    uint32_t sf2 = 0u, zg2 = 0u, d2 = 0u;
    arcx_coord_get_seq_values_for_test(c, &sf2, &zg2, &d2);
    CHECK(sf2 != sf1);
    CHECK(d2 == d1);

    CHECK(arcx_coord_budget_release(c, ARCX_COORD_PROBE_SINGLE_CAP_BYTES) == ARCX_COORD_STATUS_OK);
    uint32_t sf3 = 0u, zg3 = 0u, d3 = 0u;
    arcx_coord_get_seq_values_for_test(c, &sf3, &zg3, &d3);
    CHECK(sf3 != sf2);
    CHECK(d3 != d2);

    /* NULL check on release */
    CHECK(arcx_coord_budget_release(NULL, 1u) == ARCX_COORD_STATUS_INVALID_ARG);

    /* uint64_t overflow guard */
    {
        arcx_coord_seed_state s;
        memset(&s, 0, sizeof(s));
        s.set_cache_domain = 1u;
        s.active_probe_budget_bytes = UINT64_MAX - UINT64_C(4096);
        arcx_coord_seed_state_for_test(c, &s);

        acquired = 1;
        CHECK(arcx_coord_budget_try_reserve(
                  c, ARCX_COORD_PROBE_SINGLE_CAP_BYTES, NULL, 0u, &acquired) ==
              ARCX_COORD_STATUS_RESOURCE_LIMIT);
        CHECK(acquired == 0);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_ACTIVE);

        /* Reset seeded budget back to 0 for clean shutdown */
        s.active_probe_budget_bytes = 0u;
        arcx_coord_seed_state_for_test(c, &s);
    }

    CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_OK);

    /* Underflow on budget_release -> latch_poison, INTERNAL */
    {
        arcx_backend_coordinator *cu = alloc_coord();
        CHECK(arcx_coord_budget_release(cu, 1u) == ARCX_COORD_STATUS_INTERNAL);
        CHECK(arcx_coord_get_state_for_test(cu) == ARCX_COORD_POISONED);
    }
}

static void test_budget_unlock_fault(void) {
    clear_all_hooks();
    arcx_backend_coordinator *c = alloc_coord();
    int acquired = 1;

    arcx_plat_atomic_u32_init(&g_fault_unlock, 1u);
    arcx_plat_set_sync_fault_hook_for_test(unlock_fault_cb);

    CHECK(arcx_coord_budget_try_reserve(c, UINT64_C(1024), NULL, 0u, &acquired) ==
          ARCX_COORD_STATUS_INTERNAL);
    CHECK(acquired == 0);
    CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_POISONED);

    /* Clear hook and release the skipped native unlock on the same thread. */
    arcx_plat_atomic_u32_init(&g_fault_unlock, 0u);
    arcx_plat_set_sync_fault_hook_for_test(NULL);
    CHECK(arcx_plat_mutex_unlock(&c->cache_mutex) == 0);
}

#define BUDGET_THREADS 8u
#define BUDGET_ITERS   2000u

typedef struct budget_stress_arg {
    arcx_backend_coordinator *c;
    arcx_plat_atomic_u32 *cur_bytes_kib;
    arcx_plat_atomic_u32 *max_bytes_kib;
    arcx_plat_atomic_u32 *errs;
} budget_stress_arg;

static int budget_stress_worker(void *arg) {
    budget_stress_arg *a = (budget_stress_arg *)arg;
    const uint64_t req = UINT64_C(8) * UINT64_C(1024) * UINT64_C(1024); /* 8 MiB */
    const uint32_t req_kib = 8u * 1024u;
    const uint32_t cap_kib = 32u * 1024u;

    for (uint32_t i = 0u; i < BUDGET_ITERS; i++) {
        int acquired = 0;
        arcx_coord_status rc = arcx_coord_budget_try_reserve(a->c, req, NULL, 0u, &acquired);
        if (rc != ARCX_COORD_STATUS_OK) {
            (void)arcx_plat_atomic_u32_inc_seq(a->errs);
            return 1;
        }
        if (acquired) {
            uint32_t cur = arcx_plat_atomic_u32_load_seq(a->cur_bytes_kib);
            while (!arcx_plat_atomic_u32_cas_seq(a->cur_bytes_kib, &cur, cur + req_kib)) {
            }
            uint32_t now_cur = cur + req_kib;
            if (now_cur > cap_kib) {
                (void)arcx_plat_atomic_u32_inc_seq(a->errs);
            }
            uint32_t prev_max = arcx_plat_atomic_u32_load_seq(a->max_bytes_kib);
            while (now_cur > prev_max &&
                   !arcx_plat_atomic_u32_cas_seq(a->max_bytes_kib, &prev_max, now_cur)) {
            }
            arcx_plat_thread_yield();

            cur = arcx_plat_atomic_u32_load_seq(a->cur_bytes_kib);
            while (!arcx_plat_atomic_u32_cas_seq(a->cur_bytes_kib, &cur, cur - req_kib)) {
            }
            if (arcx_coord_budget_release(a->c, req) != ARCX_COORD_STATUS_OK) {
                (void)arcx_plat_atomic_u32_inc_seq(a->errs);
                return 2;
            }
        } else {
            arcx_plat_thread_yield();
        }
    }
    return 0;
}

static void test_budget_concurrent_stress(void) {
    clear_all_hooks();
    arcx_backend_coordinator *c = alloc_coord();
    arcx_plat_atomic_u32 cur_kib, max_kib, errs;
    arcx_plat_atomic_u32_init(&cur_kib, 0u);
    arcx_plat_atomic_u32_init(&max_kib, 0u);
    arcx_plat_atomic_u32_init(&errs, 0u);

    budget_stress_arg arg;
    arg.c = c;
    arg.cur_bytes_kib = &cur_kib;
    arg.max_bytes_kib = &max_kib;
    arg.errs = &errs;

    test_thread threads[BUDGET_THREADS];
    for (uint32_t i = 0u; i < BUDGET_THREADS; i++) {
        CHECK(test_thread_start(&threads[i], budget_stress_worker, &arg) == 0);
    }
    for (uint32_t i = 0u; i < BUDGET_THREADS; i++) {
        int wrc = -1;
        CHECK(test_thread_join(&threads[i], &wrc) == 0 && wrc == 0);
    }
    CHECK(arcx_plat_atomic_u32_load_seq(&errs) == 0u);
    CHECK(arcx_plat_atomic_u32_load_seq(&cur_kib) == 0u);
    CHECK(arcx_plat_atomic_u32_load_seq(&max_kib) <= 32u * 1024u);
    CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_OK);
}

int main(void) {
    arcx_plat_atomic_u32_init(&g_failures, 0u);
    test_budget_zero_bytes_and_states();
    test_budget_caps_overflow_and_release();
    test_budget_unlock_fault();
    test_budget_concurrent_stress();
    clear_all_hooks();

    uint32_t fails = arcx_plat_atomic_u32_load_seq(&g_failures);
    if (fails != 0u) {
        fprintf(stderr, "test_coord_budget FAILED: %u assertion(s)\n", fails);
        return 1;
    }
    printf("test_coord_budget PASS\n");
    return 0;
}
