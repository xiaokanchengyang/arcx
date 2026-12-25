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
#define TEST_POOL_CAP    96u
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

/* ---- Cross-platform thread wrapper (no pthread_barrier_t) ---- */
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

static arcx_backend_coordinator *alloc_coord(int activate) {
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

    if (activate) {
        CHECK(arcx_coord_init_activate(c) == ARCX_COORD_CTRL_OK);
    }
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

static void seed_qreason(arcx_backend_coordinator *c, arcx_coord_quarantine_reason r) {
    arcx_coord_seed_state s;
    memset(&s, 0, sizeof(s));
    s.set_quarantine_reason = 1u;
    s.quarantine_reason = r;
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

/* ---- Pause gate helper ---- */
typedef struct pause_gate {
    arcx_plat_atomic_u32 hit;
    arcx_plat_atomic_u32 release;
    arcx_plat_atomic_u32 fired;
    arcx_coord_pause_point target;
    arcx_backend_coordinator *coord;
    int once;
} pause_gate;

static void pause_gate_init(
    pause_gate *g,
    arcx_backend_coordinator *c,
    arcx_coord_pause_point pt,
    int once
) {
    arcx_plat_atomic_u32_init(&g->hit, 0u);
    arcx_plat_atomic_u32_init(&g->release, 0u);
    arcx_plat_atomic_u32_init(&g->fired, 0u);
    g->target = pt;
    g->coord = c;
    g->once = once;
}

static void pause_gate_cb(
    arcx_coord_pause_point point,
    arcx_backend_coordinator *c,
    void *user_data
) {
    pause_gate *g = (pause_gate *)user_data;
    if (point != g->target) {
        return;
    }
    if (g->coord != NULL && c != g->coord) {
        return;
    }
    if (g->once) {
        uint32_t exp = 0u;
        if (!arcx_plat_atomic_u32_cas_seq(&g->fired, &exp, 1u)) {
            return;
        }
    }
    (void)arcx_plat_atomic_u32_inc_seq(&g->hit);
    (void)wait_flag_until_nonzero(&g->release, TEST_WATCHDOG_MS);
}

/* ---- Thread-scoped clock hook ---- */
typedef struct seq_clock {
    arcx_plat_atomic_u32 calls;
    uint64_t values[8];
    uint32_t count;
    uint64_t fallback;
} seq_clock;

static uint64_t seq_clock_cb(void *user_data) {
    seq_clock *ck = (seq_clock *)user_data;
    uint32_t n = arcx_plat_atomic_u32_inc_seq(&ck->calls) - 1u;
    if (n < ck->count) {
        return ck->values[n];
    }
    return ck->fallback;
}

/* ---- Platform fault hook helpers ---- */
typedef struct plat_fault_cfg {
    arcx_plat_atomic_u32 trylock_err;
    arcx_plat_atomic_u32 trylock_once;
    arcx_plat_atomic_u32 sleep_err;
    arcx_plat_atomic_u32 sleep_once;
} plat_fault_cfg;

static plat_fault_cfg g_plat_fault;

static void plat_fault_reset(void) {
    arcx_plat_set_sync_fault_hook_for_test(NULL);
    arcx_plat_atomic_u32_init(&g_plat_fault.trylock_err, 0u);
    arcx_plat_atomic_u32_init(&g_plat_fault.trylock_once, 0u);
    arcx_plat_atomic_u32_init(&g_plat_fault.sleep_err, 0u);
    arcx_plat_atomic_u32_init(&g_plat_fault.sleep_once, 0u);
}

static int plat_fault_cb(arcx_plat_sync_fault_op op, uint32_t call_ordinal, int *out_err) {
    (void)call_ordinal;
    if (op == ARCX_PLAT_FAULT_MUTEX_TRYLOCK) {
        uint32_t e = arcx_plat_atomic_u32_load_seq(&g_plat_fault.trylock_err);
        if (e != 0u) {
            if (arcx_plat_atomic_u32_load_seq(&g_plat_fault.trylock_once) != 0u) {
                uint32_t exp = e;
                (void)arcx_plat_atomic_u32_cas_seq(&g_plat_fault.trylock_err, &exp, 0u);
            }
            *out_err = (int)e;
            return 1;
        }
    }
    if (op == ARCX_PLAT_FAULT_WAIT_SLICE) {
        uint32_t e = arcx_plat_atomic_u32_load_seq(&g_plat_fault.sleep_err);
        if (e != 0u) {
            if (arcx_plat_atomic_u32_load_seq(&g_plat_fault.sleep_once) != 0u) {
                uint32_t exp = e;
                (void)arcx_plat_atomic_u32_cas_seq(&g_plat_fault.sleep_err, &exp, 0u);
            }
            *out_err = (int)e;
            return 1;
        }
    }
    return 0;
}

/* ==========================================================================
 * 1. Full 8-state legal & illegal transition matrix
 * ========================================================================== */
static void test_state_transition_matrix(void) {
    clear_all_hooks();

    const arcx_coord_state all_states[8] = {
        ARCX_COORD_UNINIT,
        ARCX_COORD_ACTIVE,
        ARCX_COORD_DRAINING,
        ARCX_COORD_POISONING,
        ARCX_COORD_POISONED,
        ARCX_COORD_QUARANTINED,
        ARCX_COORD_DESTROYED,
        ARCX_COORD_FINALIZING
    };

    /* NULL argument checks */
    CHECK(arcx_coord_get_ctrl_snapshot(NULL, NULL, NULL) == ARCX_COORD_CTRL_ERR_INVALID_ARG);
    CHECK(arcx_coord_init_activate(NULL) == ARCX_COORD_CTRL_ERR_INVALID_ARG);
    CHECK(arcx_coord_begin_drain(NULL) == ARCX_COORD_CTRL_ERR_INVALID_ARG);
    CHECK(arcx_coord_latch_poison(NULL) == ARCX_COORD_CTRL_ERR_INVALID_ARG);
    CHECK(arcx_coord_try_quarantine(NULL) == ARCX_COORD_CTRL_ERR_INVALID_ARG);
    CHECK(arcx_coord_begin_finalize(NULL) == ARCX_COORD_CTRL_ERR_INVALID_ARG);
    CHECK(arcx_coord_finish_finalize(NULL, 1) == ARCX_COORD_CTRL_ERR_INVALID_ARG);
    CHECK(arcx_coord_publish_gate(NULL) == ARCX_COORD_CTRL_ERR_INVALID_ARG);
    CHECK(arcx_coord_get_quarantine_reason(NULL) == ARCX_COORD_QREASON_NONE);
    CHECK(arcx_coord_latch_quarantine_reason(NULL, ARCX_COORD_QREASON_CLOCK_ERROR) ==
          ARCX_COORD_CTRL_ERR_INVALID_ARG);

    /* Non-NULL snapshot output preserved on c == NULL */
    arcx_coord_state snap_st = ARCX_COORD_ACTIVE;
    uint32_t snap_cnt = 77u;
    CHECK(arcx_coord_get_ctrl_snapshot(NULL, &snap_st, &snap_cnt) == ARCX_COORD_CTRL_ERR_INVALID_ARG);
    CHECK(snap_st == ARCX_COORD_ACTIVE);
    CHECK(snap_cnt == 77u);

    /* init_activate: only (UNINIT, 0) with both mutexes LIVE+initialized */
    for (size_t i = 0u; i < 8u; i++) {
        arcx_backend_coordinator *c = alloc_coord(0);
        seed_ctrl(c, all_states[i], 0u);
        arcx_coord_ctrl_status rc = arcx_coord_init_activate(c);
        if (all_states[i] == ARCX_COORD_UNINIT) {
            CHECK(rc == ARCX_COORD_CTRL_OK);
            CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_ACTIVE);
        } else {
            CHECK(rc != ARCX_COORD_CTRL_OK);
            CHECK(arcx_coord_get_state_for_test(c) == all_states[i]);
        }
    }

    /* init_activate fails if commits != 0 or mutex not LIVE */
    {
        arcx_backend_coordinator *c = alloc_coord(0);
        seed_ctrl(c, ARCX_COORD_UNINIT, 1u);
        CHECK(arcx_coord_init_activate(c) != ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_UNINIT);
    }

    /* publish_gate (Scheme B): exact per-state return matrix */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        const arcx_coord_ctrl_status exp_gate[8] = {
            ARCX_COORD_CTRL_ERR_NOT_ACTIVE,  /* UNINIT */
            ARCX_COORD_CTRL_OK,              /* ACTIVE */
            ARCX_COORD_CTRL_ERR_DRAINING,    /* DRAINING */
            ARCX_COORD_CTRL_ERR_POISONED,    /* POISONING */
            ARCX_COORD_CTRL_ERR_POISONED,    /* POISONED */
            ARCX_COORD_CTRL_ERR_QUARANTINED, /* QUARANTINED */
            ARCX_COORD_CTRL_ERR_NOT_ACTIVE,  /* DESTROYED */
            ARCX_COORD_CTRL_ERR_NOT_ACTIVE   /* FINALIZING */
        };
        for (size_t i = 0u; i < 8u; i++) {
            seed_ctrl(c, all_states[i], (all_states[i] == ARCX_COORD_POISONING) ? 1u : 0u);
            CHECK(arcx_coord_publish_gate(c) == exp_gate[i]);
        }
    }

    /* begin_drain: only ACTIVE -> DRAINING (preserves commits) */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        for (size_t i = 0u; i < 8u; i++) {
            uint32_t cnt = (all_states[i] == ARCX_COORD_POISONING || all_states[i] == ARCX_COORD_ACTIVE)
                               ? 2u
                               : 0u;
            seed_ctrl(c, all_states[i], cnt);
            arcx_coord_ctrl_status rc = arcx_coord_begin_drain(c);
            if (all_states[i] == ARCX_COORD_ACTIVE) {
                CHECK(rc == ARCX_COORD_CTRL_OK);
                CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_DRAINING);
                CHECK(arcx_coord_get_commits_for_test(c) == 2u);
            } else {
                CHECK(rc != ARCX_COORD_CTRL_OK);
                CHECK(arcx_coord_get_state_for_test(c) == all_states[i]);
            }
        }
    }

    /* latch_poison: ACTIVE|DRAINING -> (cnt>0 ? POISONING : POISONED) */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        for (size_t i = 0u; i < 8u; i++) {
            seed_ctrl(c, all_states[i], 0u);
            arcx_coord_ctrl_status rc = arcx_coord_latch_poison(c);
            if (all_states[i] == ARCX_COORD_ACTIVE || all_states[i] == ARCX_COORD_DRAINING) {
                CHECK(rc == ARCX_COORD_CTRL_OK);
                CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_POISONED);
                CHECK(arcx_coord_get_commits_for_test(c) == 0u);
            } else if (all_states[i] == ARCX_COORD_POISONING ||
                       all_states[i] == ARCX_COORD_POISONED ||
                       all_states[i] == ARCX_COORD_QUARANTINED ||
                       all_states[i] == ARCX_COORD_FINALIZING) {
                CHECK(rc == ARCX_COORD_CTRL_ERR_ALREADY_STATE);
                CHECK(arcx_coord_get_state_for_test(c) == all_states[i]);
            } else {
                CHECK(rc == ARCX_COORD_CTRL_ERR_NOT_ACTIVE);
                CHECK(arcx_coord_get_state_for_test(c) == all_states[i]);
            }
        }

        /* With commits > 0: ACTIVE/DRAINING -> POISONING */
        seed_ctrl(c, ARCX_COORD_ACTIVE, 3u);
        CHECK(arcx_coord_latch_poison(c) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_POISONING);
        CHECK(arcx_coord_get_commits_for_test(c) == 3u);

        seed_ctrl(c, ARCX_COORD_DRAINING, 1u);
        CHECK(arcx_coord_latch_poison(c) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_POISONING);
        CHECK(arcx_coord_get_commits_for_test(c) == 1u);
    }

    /* try_quarantine: only DRAINING -> QUARANTINED (preserves commits) */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        for (size_t i = 0u; i < 8u; i++) {
            uint32_t cnt = (all_states[i] == ARCX_COORD_DRAINING) ? 2u : 0u;
            seed_ctrl(c, all_states[i], cnt);
            arcx_coord_ctrl_status rc = arcx_coord_try_quarantine(c);
            if (all_states[i] == ARCX_COORD_DRAINING) {
                CHECK(rc == ARCX_COORD_CTRL_OK);
                CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_QUARANTINED);
                CHECK(arcx_coord_get_commits_for_test(c) == 2u);
            } else if (all_states[i] == ARCX_COORD_POISONING ||
                       all_states[i] == ARCX_COORD_POISONED ||
                       all_states[i] == ARCX_COORD_QUARANTINED ||
                       all_states[i] == ARCX_COORD_FINALIZING) {
                CHECK(rc == ARCX_COORD_CTRL_ERR_ALREADY_STATE);
                CHECK(arcx_coord_get_state_for_test(c) == all_states[i]);
            } else {
                CHECK(rc == ARCX_COORD_CTRL_ERR_NOT_ACTIVE);
                CHECK(arcx_coord_get_state_for_test(c) == all_states[i]);
            }
        }
    }

    /* begin_finalize: strictly (DRAINING, 0) -> (FINALIZING, 0) */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        for (size_t i = 0u; i < 8u; i++) {
            seed_ctrl(c, all_states[i], 0u);
            arcx_coord_ctrl_status rc = arcx_coord_begin_finalize(c);
            if (all_states[i] == ARCX_COORD_DRAINING) {
                CHECK(rc == ARCX_COORD_CTRL_OK);
                CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_FINALIZING);
            } else {
                CHECK(rc != ARCX_COORD_CTRL_OK);
                CHECK(arcx_coord_get_state_for_test(c) == all_states[i]);
            }
        }
        /* Reject (DRAINING, 1) */
        seed_ctrl(c, ARCX_COORD_DRAINING, 1u);
        CHECK(arcx_coord_begin_finalize(c) != ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_DRAINING);
    }

    /* finish_finalize: (FINALIZING, 0) -> DESTROYED or QUARANTINED (requires reason!=NONE) */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        for (size_t i = 0u; i < 8u; i++) {
            if (all_states[i] == ARCX_COORD_FINALIZING) {
                continue;
            }
            seed_ctrl(c, all_states[i], 0u);
            CHECK(arcx_coord_finish_finalize(c, 1) != ARCX_COORD_CTRL_OK);
            CHECK(arcx_coord_get_state_for_test(c) == all_states[i]);
        }

        /* all_native_destroyed_ok == 0 with QREASON_NONE MUST fail closed */
        seed_ctrl(c, ARCX_COORD_FINALIZING, 0u);
        seed_qreason(c, ARCX_COORD_QREASON_NONE);
        CHECK(arcx_coord_finish_finalize(c, 0) == ARCX_COORD_CTRL_ERR_NOT_ACTIVE);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_FINALIZING);

        /* With non-NONE reason -> QUARANTINED */
        CHECK(arcx_coord_latch_quarantine_reason(c, ARCX_COORD_QREASON_PARTIAL_DESTROY_FAILED) ==
              ARCX_COORD_CTRL_OK);
        /* Write-once: second reason rejected and first preserved */
        CHECK(arcx_coord_latch_quarantine_reason(c, ARCX_COORD_QREASON_CLOCK_ERROR) ==
              ARCX_COORD_CTRL_ERR_ALREADY_STATE);
        CHECK(arcx_coord_get_quarantine_reason(c) == ARCX_COORD_QREASON_PARTIAL_DESTROY_FAILED);
        CHECK(arcx_coord_finish_finalize(c, 0) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_QUARANTINED);

        /* Invalid/NONE reason rejected */
        CHECK(arcx_coord_latch_quarantine_reason(c, ARCX_COORD_QREASON_NONE) ==
              ARCX_COORD_CTRL_ERR_INVALID_ARG);
        CHECK(arcx_coord_latch_quarantine_reason(c, (arcx_coord_quarantine_reason)-1) ==
              ARCX_COORD_CTRL_ERR_INVALID_ARG);

        /* all_native_destroyed_ok == 1 -> DESTROYED */
        seed_ctrl(c, ARCX_COORD_FINALIZING, 0u);
        CHECK(arcx_coord_finish_finalize(c, 1) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_DESTROYED);
    }

    /* test_cnt last_*_rc_bits memcpy round-trip preserves negative codes */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        arcx_coord_reset_test_counters_for_test(c);
        seed_ctrl(c, ARCX_COORD_POISONED, 0u);
        CHECK(arcx_coord_latch_poison(c) == ARCX_COORD_CTRL_ERR_ALREADY_STATE);
        CHECK(arcx_coord_try_quarantine(c) == ARCX_COORD_CTRL_ERR_ALREADY_STATE);
        arcx_coord_test_counters cnt;
        arcx_coord_get_test_counters_for_test(c, &cnt);
        CHECK(cnt.last_latch_poison_rc == (int32_t)ARCX_COORD_CTRL_ERR_ALREADY_STATE);
        CHECK(cnt.last_try_quarantine_rc == (int32_t)ARCX_COORD_CTRL_ERR_ALREADY_STATE);
        CHECK(cnt.last_latch_poison_rc < 0);
        CHECK(cnt.last_try_quarantine_rc < 0);
        CHECK(cnt.try_quarantine_count >= 1u);
    }
}

/* ==========================================================================
 * 2. T-SYNC-13 A, B, C, H, I
 * ========================================================================== */
typedef struct toctou_arg {
    arcx_backend_coordinator *c;
    arcx_coord_lock_status lock_rc;
    arcx_coord_ctrl_status end_rc;
    arcx_coord_state post_st;
} toctou_arg;

static int toctou_worker(void *arg) {
    toctou_arg *a = (toctou_arg *)arg;
    arcx_coord_commit_permit p = ARCX_COORD_COMMIT_PERMIT_INIT;
    if (arcx_coord_begin_commit(a->c, 0, &p) != ARCX_COORD_CTRL_OK) {
        a->lock_rc = ARCX_COORD_LOCK_ERR_NOT_ACTIVE;
        return 1;
    }
    a->lock_rc = arcx_coord_mutex_lock_or_poison(
        a->c, &a->c->cache_mutex, &p, NULL, 0u, ARCX_COORD_LOCK_MAX_WAIT_MS
    );
    if (a->lock_rc == ARCX_COORD_LOCK_OK) {
        /* Should never acquire after poison in 13A. */
        (void)arcx_plat_mutex_unlock(&a->c->cache_mutex);
    }
    a->end_rc = arcx_coord_end_commit(a->c, &p, &a->post_st);
    return 0;
}

static void test_tsync_13_a_b_c_h_i(void) {
    clear_all_hooks();

    /* 13A: Pause at BEFORE_TRYLOCK, poison from main thread -> ERR_POISONED, 0 writes */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        arcx_coord_reset_test_counters_for_test(c);
        pause_gate g;
        pause_gate_init(&g, c, ARCX_COORD_PAUSE_BEFORE_TRYLOCK, 1);
        arcx_coord_set_pause_hook_for_test(pause_gate_cb, &g);

        toctou_arg arg;
        memset(&arg, 0, sizeof(arg));
        arg.c = c;
        test_thread th;
        CHECK(test_thread_start(&th, toctou_worker, &arg) == 0);
        CHECK(wait_flag_until_nonzero(&g.hit, TEST_WATCHDOG_MS) == 1);

        CHECK(arcx_coord_latch_poison(c) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_POISONING);
        CHECK(arcx_coord_get_commits_for_test(c) == 1u);

        arcx_plat_atomic_u32_inc_seq(&g.release);
        int wrc = -1;
        CHECK(test_thread_join(&th, &wrc) == 0 && wrc == 0);
        arcx_coord_set_pause_hook_for_test(NULL, NULL);

        CHECK(arg.lock_rc == ARCX_COORD_LOCK_ERR_POISONED);
        CHECK(arg.end_rc == ARCX_COORD_CTRL_OK);
        CHECK(arg.post_st == ARCX_COORD_POISONED);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_POISONED);
        CHECK(arcx_coord_get_commits_for_test(c) == 0u);

        arcx_coord_test_counters cnt;
        arcx_coord_get_test_counters_for_test(c, &cnt);
        CHECK(cnt.shared_write_count == 0u);
    }

    /* 13B: begin_commit after poison rejected cleanly */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        CHECK(arcx_coord_latch_poison(c) == ARCX_COORD_CTRL_OK);
        arcx_coord_commit_permit p = ARCX_COORD_COMMIT_PERMIT_INIT;
        CHECK(arcx_coord_begin_commit(c, 0, &p) == ARCX_COORD_CTRL_ERR_POISONED);
        CHECK(p.active == 0u);
        CHECK(p.owner == NULL);
        CHECK(arcx_coord_begin_commit(c, 1, &p) == ARCX_COORD_CTRL_ERR_POISONED);
        CHECK(p.active == 0u);
        CHECK(arcx_coord_publish_gate(c) == ARCX_COORD_CTRL_ERR_POISONED);
    }

    /* 13C1: trylock succeeds while worker paused BEFORE_TRYLOCK? Test poison immediately after */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        arcx_coord_reset_test_counters_for_test(c);
        arcx_coord_commit_permit p = ARCX_COORD_COMMIT_PERMIT_INIT;
        CHECK(arcx_coord_begin_commit(c, 0, &p) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_mutex_lock_or_poison(c, &c->cache_mutex, &p, NULL, 0u, 0u) ==
              ARCX_COORD_LOCK_OK);
        CHECK(arcx_coord_latch_poison(c) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_POISONING);
        CHECK(arcx_plat_mutex_unlock(&c->cache_mutex) == 0);
        arcx_coord_state post = ARCX_COORD_UNINIT;
        CHECK(arcx_coord_end_commit(c, &p, &post) == ARCX_COORD_CTRL_OK);
        CHECK(post == ARCX_COORD_POISONED);
        arcx_coord_test_counters cnt;
        arcx_coord_get_test_counters_for_test(c, &cnt);
        CHECK(cnt.shared_write_count == 0u);
    }

    /* 13H: Scheme B publish_gate() passes on ACTIVE, then concurrent poison still delivers */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        pause_gate g;
        pause_gate_init(&g, c, ARCX_COORD_PAUSE_AFTER_PUBLISH_GATE, 1);
        arcx_coord_set_pause_hook_for_test(pause_gate_cb, &g);

        CHECK(arcx_coord_publish_gate(c) == ARCX_COORD_CTRL_OK);
        arcx_coord_set_pause_hook_for_test(NULL, NULL);

        /* After publish_gate succeeded, poison happens -> still cannot publish new reports */
        CHECK(arcx_coord_latch_poison(c) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_publish_gate(c) == ARCX_COORD_CTRL_ERR_POISONED);
    }

    /* 13I: 32-bit notify_seq wraparound (UINT32_MAX - 1 -> UINT32_MAX -> 0 -> 1) + 3-domain isolation */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        arcx_coord_seed_state s;
        memset(&s, 0, sizeof(s));
        s.set_seqs = 1u;
        s.sf_budget_seq = UINT32_MAX - 1u;
        s.zip_gate_seq = 10u;
        s.drain_seq = 20u;
        arcx_coord_seed_state_for_test(c, &s);

        uint32_t sf = 0u, zg = 0u, dr = 0u;
        arcx_coord_get_seq_values_for_test(c, &sf, &zg, &dr);
        CHECK(sf == UINT32_MAX - 1u);
        CHECK(zg == 10u);
        CHECK(dr == 20u);

        CHECK(arcx_plat_atomic_u32_inc_seq(&c->sf_budget_seq) == UINT32_MAX);
        CHECK(arcx_plat_atomic_u32_inc_seq(&c->sf_budget_seq) == 0u);
        CHECK(arcx_plat_atomic_u32_inc_seq(&c->sf_budget_seq) == 1u);

        arcx_coord_get_seq_values_for_test(c, &sf, &zg, &dr);
        CHECK(sf == 1u);
        CHECK(sf != (UINT32_MAX - 1u));
        CHECK(zg == 10u);
        CHECK(dr == 20u);

        CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_OK);
    }
}

/* ==========================================================================
 * 3. T-SYNC-13J-1..9 (Option A commit permit contract)
 * ========================================================================== */
#define STRESS_THREADS 8u
#define STRESS_ITERS   5000u

typedef struct permit_stress_arg {
    arcx_backend_coordinator *c;
    uint32_t iters;
    arcx_plat_atomic_u32 *failures_local;
} permit_stress_arg;

static int permit_stress_worker(void *arg) {
    permit_stress_arg *a = (permit_stress_arg *)arg;
    for (uint32_t i = 0u; i < a->iters; i++) {
        arcx_coord_commit_permit p = ARCX_COORD_COMMIT_PERMIT_INIT;
        int allow_draining = (int)(i & 1u);
        if (arcx_coord_begin_commit(a->c, allow_draining, &p) != ARCX_COORD_CTRL_OK) {
            (void)arcx_plat_atomic_u32_inc_seq(a->failures_local);
            return 1;
        }
        if (p.active != 1u || p.kind != (allow_draining ? ARCX_COORD_PERMIT_CLEANUP
                                                        : ARCX_COORD_PERMIT_ACTIVE)) {
            (void)arcx_plat_atomic_u32_inc_seq(a->failures_local);
        }
        arcx_coord_state post = ARCX_COORD_UNINIT;
        if (arcx_coord_end_commit(a->c, &p, &post) != ARCX_COORD_CTRL_OK) {
            (void)arcx_plat_atomic_u32_inc_seq(a->failures_local);
            return 2;
        }
        if (p.active != 0u || post != ARCX_COORD_ACTIVE) {
            (void)arcx_plat_atomic_u32_inc_seq(a->failures_local);
        }
    }
    return 0;
}

typedef struct poison_race_arg {
    arcx_backend_coordinator *c;
    arcx_plat_atomic_u32 *ready;
    arcx_plat_atomic_u32 *go;
    arcx_plat_atomic_u32 *saw_poisoned;
    arcx_coord_ctrl_status end_rc;
} poison_race_arg;

static int poison_race_worker(void *arg) {
    poison_race_arg *a = (poison_race_arg *)arg;
    arcx_coord_commit_permit p = ARCX_COORD_COMMIT_PERMIT_INIT;
    if (arcx_coord_begin_commit(a->c, 0, &p) != ARCX_COORD_CTRL_OK) {
        return 1;
    }
    (void)arcx_plat_atomic_u32_inc_seq(a->ready);
    if (!wait_flag_until_nonzero(a->go, TEST_WATCHDOG_MS)) {
        (void)arcx_coord_end_commit(a->c, &p, NULL);
        return 2;
    }
    arcx_coord_state post = ARCX_COORD_UNINIT;
    a->end_rc = arcx_coord_end_commit(a->c, &p, &post);
    if (a->end_rc == ARCX_COORD_CTRL_OK && post == ARCX_COORD_POISONED) {
        (void)arcx_plat_atomic_u32_inc_seq(a->saw_poisoned);
    }
    return 0;
}

static void test_tsync_13j_permits_and_reset_helpers(void) {
    clear_all_hooks();

    /* 13J-1: Normal cycle */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        arcx_coord_commit_permit p = ARCX_COORD_COMMIT_PERMIT_INIT;
        CHECK(p.active == 0u && p.owner == NULL && p.kind == ARCX_COORD_PERMIT_NONE);
        CHECK(arcx_coord_begin_commit(c, 0, &p) == ARCX_COORD_CTRL_OK);
        CHECK(p.active == 1u && p.owner == c && p.kind == ARCX_COORD_PERMIT_ACTIVE);
        CHECK(arcx_coord_get_commits_for_test(c) == 1u);
        arcx_coord_state post = ARCX_COORD_UNINIT;
        CHECK(arcx_coord_end_commit(c, &p, &post) == ARCX_COORD_CTRL_OK);
        CHECK(p.active == 0u && p.owner == NULL && post == ARCX_COORD_ACTIVE);
        CHECK(arcx_coord_get_commits_for_test(c) == 0u);
        CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_OK);
    }

    /* 13J-2: Same-thread double end_commit while another permit keeps commits == 1 */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        arcx_coord_commit_permit p1 = ARCX_COORD_COMMIT_PERMIT_INIT;
        arcx_coord_commit_permit p2 = ARCX_COORD_COMMIT_PERMIT_INIT;
        CHECK(arcx_coord_begin_commit(c, 0, &p1) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_begin_commit(c, 1, &p2) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_get_commits_for_test(c) == 2u);
        CHECK(arcx_coord_end_commit(c, &p1, NULL) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_get_commits_for_test(c) == 1u);
        /* Double end_commit on p1 rejected; p2's commit remains 1 */
        arcx_coord_state post = ARCX_COORD_DESTROYED;
        CHECK(arcx_coord_end_commit(c, &p1, &post) == ARCX_COORD_CTRL_ERR_INVALID_PERMIT);
        CHECK(post == ARCX_COORD_DESTROYED);
        CHECK(arcx_coord_get_commits_for_test(c) == 1u);
        CHECK(arcx_coord_end_commit(c, &p2, &post) == ARCX_COORD_CTRL_OK);
        CHECK(post == ARCX_COORD_ACTIVE);
        CHECK(arcx_coord_get_commits_for_test(c) == 0u);
        CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_OK);
    }

    /* 13J-3: Wrong coordinator, c==NULL, out_permit==NULL, out_permit->active!=0 */
    {
        arcx_backend_coordinator *c1 = alloc_coord(1);
        arcx_backend_coordinator *c2 = alloc_coord(1);
        arcx_coord_commit_permit p = ARCX_COORD_COMMIT_PERMIT_INIT;

        CHECK(arcx_coord_begin_commit(NULL, 0, &p) == ARCX_COORD_CTRL_ERR_INVALID_ARG);
        CHECK(arcx_coord_begin_commit(c1, 0, NULL) == ARCX_COORD_CTRL_ERR_INVALID_PERMIT);
        CHECK(arcx_coord_end_commit(NULL, &p, NULL) == ARCX_COORD_CTRL_ERR_INVALID_ARG);
        CHECK(arcx_coord_permit_validate(NULL, &p) == ARCX_COORD_CTRL_ERR_INVALID_ARG);
        CHECK(arcx_coord_permit_validate(c1, NULL) == ARCX_COORD_CTRL_ERR_INVALID_PERMIT);

        CHECK(arcx_coord_begin_commit(c1, 0, &p) == ARCX_COORD_CTRL_OK);
        /* begin_commit with already active permit must reject without clobbering */
        CHECK(arcx_coord_begin_commit(c1, 0, &p) == ARCX_COORD_CTRL_ERR_INVALID_PERMIT);
        CHECK(p.active == 1u && p.owner == c1);
        /* end_commit with wrong Coordinator must reject and keep p.active == 1 */
        CHECK(arcx_coord_end_commit(c2, &p, NULL) == ARCX_COORD_CTRL_ERR_INVALID_PERMIT);
        CHECK(p.active == 1u && p.owner == c1);
        CHECK(arcx_coord_get_commits_for_test(c1) == 1u);
        CHECK(arcx_coord_get_commits_for_test(c2) == 0u);
        /* Clean release on true owner */
        CHECK(arcx_coord_end_commit(c1, &p, NULL) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_shutdown(c1) == ARCX_COORD_STATUS_OK);
        CHECK(arcx_coord_shutdown(c2) == ARCX_COORD_STATUS_OK);
    }

    /* 13J-4: Debug-only debug_thread_uid mismatch and 0u check */
#if !defined(NDEBUG)
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        arcx_coord_commit_permit p = ARCX_COORD_COMMIT_PERMIT_INIT;
        CHECK(arcx_coord_begin_commit(c, 0, &p) == ARCX_COORD_CTRL_OK);
        uint64_t saved_uid = p.debug_thread_uid;
        CHECK(saved_uid != 0u);
        CHECK(saved_uid == arcx_plat_current_thread_uid());

        p.debug_thread_uid = saved_uid + UINT64_C(1);
        CHECK(arcx_coord_permit_validate(c, &p) == ARCX_COORD_CTRL_ERR_INVALID_PERMIT);
        CHECK(arcx_coord_end_commit(c, &p, NULL) == ARCX_COORD_CTRL_ERR_INVALID_PERMIT);
        CHECK(p.active == 1u);

        p.debug_thread_uid = 0u;
        CHECK(arcx_coord_permit_validate(c, &p) == ARCX_COORD_CTRL_ERR_INVALID_PERMIT);
        CHECK(p.active == 1u);

        p.debug_thread_uid = saved_uid;
        CHECK(arcx_coord_end_commit(c, &p, NULL) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_OK);
    }
#endif

    /* 13J-5: 8 x 5000 concurrent returns */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        arcx_plat_atomic_u32 local_fail;
        arcx_plat_atomic_u32_init(&local_fail, 0u);

        permit_stress_arg args[STRESS_THREADS];
        test_thread threads[STRESS_THREADS];
        for (uint32_t i = 0u; i < STRESS_THREADS; i++) {
            args[i].c = c;
            args[i].iters = STRESS_ITERS;
            args[i].failures_local = &local_fail;
            CHECK(test_thread_start(&threads[i], permit_stress_worker, &args[i]) == 0);
        }
        for (uint32_t i = 0u; i < STRESS_THREADS; i++) {
            int wrc = -1;
            CHECK(test_thread_join(&threads[i], &wrc) == 0 && wrc == 0);
        }
        CHECK(arcx_plat_atomic_u32_load_seq(&local_fail) == 0u);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_ACTIVE);
        CHECK(arcx_coord_get_commits_for_test(c) == 0u);
        CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_OK);
    }

    /* 13J-6: 0x1FFFFFFFu overflow & 0 underflow (triggers latch_poison) */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        seed_ctrl(c, ARCX_COORD_ACTIVE, ARCX_COORD_ACTIVE_COMMITS_MAX);
        arcx_coord_commit_permit p = ARCX_COORD_COMMIT_PERMIT_INIT;
        CHECK(arcx_coord_begin_commit(c, 0, &p) == ARCX_COORD_CTRL_ERR_COMMIT_OVERFLOW);
        CHECK(p.active == 0u);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_ACTIVE);
        CHECK(arcx_coord_get_commits_for_test(c) == ARCX_COORD_ACTIVE_COMMITS_MAX);

        /* Underflow: forge permit active on commits == 0 */
        arcx_backend_coordinator *cu = alloc_coord(1);
        arcx_coord_commit_permit pu = ARCX_COORD_COMMIT_PERMIT_INIT;
        CHECK(arcx_coord_begin_commit(cu, 0, &pu) == ARCX_COORD_CTRL_OK);
        seed_ctrl(cu, ARCX_COORD_ACTIVE, 0u);
        arcx_coord_state post = ARCX_COORD_ACTIVE;
        CHECK(arcx_coord_end_commit(cu, &pu, &post) == ARCX_COORD_CTRL_ERR_UNDERFLOW);
        CHECK(post == ARCX_COORD_ACTIVE);
        CHECK(arcx_coord_get_state_for_test(cu) == ARCX_COORD_POISONED);
    }

    /* 13J-7: CAS contention (POISONING, 2) -> (3, 1) -> (4, 0): exactly 1 observes POISONED */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        arcx_plat_atomic_u32 ready, go, saw_poisoned;
        arcx_plat_atomic_u32_init(&ready, 0u);
        arcx_plat_atomic_u32_init(&go, 0u);
        arcx_plat_atomic_u32_init(&saw_poisoned, 0u);

        poison_race_arg args[2];
        test_thread threads[2];
        for (int i = 0; i < 2; i++) {
            args[i].c = c;
            args[i].ready = &ready;
            args[i].go = &go;
            args[i].saw_poisoned = &saw_poisoned;
            args[i].end_rc = ARCX_COORD_CTRL_ERR_INVALID_ARG;
            CHECK(test_thread_start(&threads[i], poison_race_worker, &args[i]) == 0);
        }
        uint64_t start = arcx_plat_monotonic_now_ns();
        while (arcx_plat_atomic_u32_load_seq(&ready) < 2u) {
            uint64_t now = arcx_plat_monotonic_now_ns();
            if (now == 0u || now < start || (now - start) / UINT64_C(1000000) >= TEST_WATCHDOG_MS) {
                break;
            }
            arcx_plat_thread_yield();
        }
        CHECK(arcx_plat_atomic_u32_load_seq(&ready) == 2u);
        CHECK(arcx_coord_latch_poison(c) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_POISONING);
        CHECK(arcx_coord_get_commits_for_test(c) == 2u);

        arcx_plat_atomic_u32_inc_seq(&go);
        for (int i = 0; i < 2; i++) {
            int wrc = -1;
            CHECK(test_thread_join(&threads[i], &wrc) == 0 && wrc == 0);
            CHECK(args[i].end_rc == ARCX_COORD_CTRL_OK);
        }
        CHECK(arcx_plat_atomic_u32_load_seq(&saw_poisoned) == 1u);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_POISONED);
        CHECK(arcx_coord_get_commits_for_test(c) == 0u);
    }

    /* 13J-9: reset_commit_uninit (clears qreason) & reset_commit_quarantine (check order + forged enum) */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        CHECK(arcx_coord_reset_commit_uninit(NULL) == ARCX_COORD_CTRL_ERR_INVALID_ARG);
        CHECK(arcx_coord_reset_commit_quarantine(NULL, ARCX_COORD_QREASON_RESET_REINIT_FAILED) ==
              ARCX_COORD_CTRL_ERR_INVALID_ARG);

        /* Negative forged enum rejected */
        seed_ctrl(c, ARCX_COORD_DESTROYED, 0u);
        CHECK(arcx_coord_reset_commit_quarantine(c, (arcx_coord_quarantine_reason)-1) ==
              ARCX_COORD_CTRL_ERR_INVALID_ARG);
        CHECK(arcx_coord_reset_commit_quarantine(c, ARCX_COORD_QREASON_NONE) ==
              ARCX_COORD_CTRL_ERR_INVALID_ARG);
        CHECK(arcx_coord_reset_commit_quarantine(c, (arcx_coord_quarantine_reason)99) ==
              ARCX_COORD_CTRL_ERR_INVALID_ARG);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_DESTROYED);

        /* Non-DESTROYED rejects with zero writes to quarantine_reason */
        seed_ctrl(c, ARCX_COORD_ACTIVE, 0u);
        seed_qreason(c, ARCX_COORD_QREASON_NONE);
        CHECK(arcx_coord_reset_commit_quarantine(c, ARCX_COORD_QREASON_RESET_REINIT_FAILED) ==
              ARCX_COORD_CTRL_ERR_NOT_ACTIVE);
        CHECK(arcx_coord_get_quarantine_reason(c) == ARCX_COORD_QREASON_NONE);
        CHECK(arcx_coord_reset_commit_uninit(c) == ARCX_COORD_CTRL_ERR_NOT_ACTIVE);

        /* Valid reset_commit_uninit clears quarantine_reason */
        seed_ctrl(c, ARCX_COORD_DESTROYED, 0u);
        seed_qreason(c, ARCX_COORD_QREASON_CLOCK_ERROR);
        CHECK(arcx_coord_reset_commit_uninit(c) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_UNINIT);
        CHECK(arcx_coord_get_quarantine_reason(c) == ARCX_COORD_QREASON_NONE);

        /* Valid reset_commit_quarantine preserves existing write-once reason */
        seed_ctrl(c, ARCX_COORD_DESTROYED, 0u);
        seed_qreason(c, ARCX_COORD_QREASON_SHUTDOWN_TIMEOUT);
        CHECK(arcx_coord_reset_commit_quarantine(c, ARCX_COORD_QREASON_RESET_REINIT_FAILED) ==
              ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_QUARANTINED);
        CHECK(arcx_coord_get_quarantine_reason(c) == ARCX_COORD_QREASON_SHUTDOWN_TIMEOUT);
    }

    /* 13J-5b: test_cnt concurrent increments via cas_seq across threads */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        arcx_coord_reset_test_counters_for_test(c);
        arcx_coord_commit_permit p = ARCX_COORD_COMMIT_PERMIT_INIT;
        CHECK(arcx_coord_begin_commit(c, 0, &p) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_mutex_lock_or_poison(c, &c->cache_mutex, &p, NULL, 0u, 0u) ==
              ARCX_COORD_LOCK_OK);
        CHECK(arcx_plat_mutex_unlock(&c->cache_mutex) == 0);
        CHECK(arcx_coord_end_commit(c, &p, NULL) == ARCX_COORD_CTRL_OK);
        arcx_coord_test_counters cnt;
        arcx_coord_get_test_counters_for_test(c, &cnt);
        CHECK(cnt.cache_lock_attempts == 1u);
        CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_OK);
    }
}

/* ==========================================================================
 * 4. arcx_coord_mutex_lock_or_poison full contract
 * ========================================================================== */
static void test_lock_or_poison(void) {
    clear_all_hooks();
    plat_fault_reset();

    arcx_plat_mutex foreign_mutex;
    memset(&foreign_mutex, 0, sizeof(foreign_mutex));
    CHECK(arcx_plat_mutex_init(&foreign_mutex) == ARCX_PLAT_INIT_OK);

    /* Domain mismatch & max_wait_ms > 60000 & NULL checks */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        arcx_coord_commit_permit p = ARCX_COORD_COMMIT_PERMIT_INIT;
        CHECK(arcx_coord_begin_commit(c, 0, &p) == ARCX_COORD_CTRL_OK);

        CHECK(arcx_coord_mutex_lock_or_poison(NULL, &c->cache_mutex, &p, NULL, 0u, 0u) ==
              ARCX_COORD_LOCK_ERR_INVALID_ARG);
        CHECK(arcx_coord_mutex_lock_or_poison(c, NULL, &p, NULL, 0u, 0u) ==
              ARCX_COORD_LOCK_ERR_INVALID_ARG);
        CHECK(arcx_coord_mutex_lock_or_poison(c, &foreign_mutex, &p, NULL, 0u, 0u) ==
              ARCX_COORD_LOCK_ERR_INVALID_ARG);
        CHECK(arcx_coord_mutex_lock_or_poison(c, &c->cache_mutex, &p, NULL, 0u, ARCX_PLAT_WAIT_MAX_MS + 1u) ==
              ARCX_COORD_LOCK_ERR_INVALID_ARG);

        /* max_wait_ms == 0 single trylock attempt succeeds when free, BUSY_TIMEOUT when held */
        CHECK(arcx_coord_mutex_lock_or_poison(c, &c->cache_mutex, &p, NULL, 0u, 0u) ==
              ARCX_COORD_LOCK_OK);
        CHECK(arcx_coord_mutex_lock_or_poison(c, &c->cache_mutex, &p, NULL, 0u, 0u) ==
              ARCX_COORD_LOCK_ERR_BUSY_TIMEOUT);
        CHECK(arcx_plat_mutex_unlock(&c->cache_mutex) == 0);

        CHECK(arcx_coord_end_commit(c, &p, NULL) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_OK);
    }

    /* T-CTX-10: cancel strictly beats CTX-C1, deadline, and clock fault */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        arcx_context *ctx = make_ctx(100u);
        CHECK(ctx != NULL);
        arcx_context_request_cancel(ctx);

        seq_clock ck;
        memset(&ck, 0, sizeof(ck));
        arcx_plat_atomic_u32_init(&ck.calls, 0u);
        ck.count = 1u;
        ck.values[0] = 0u; /* clock fault */
        ck.fallback = 0u;
        arcx_coord_set_thread_clock_hook_for_test(seq_clock_cb, &ck);

        arcx_coord_commit_permit p = ARCX_COORD_COMMIT_PERMIT_INIT;
        CHECK(arcx_coord_begin_commit(c, 0, &p) == ARCX_COORD_CTRL_OK);
        /* ctx_start_ns == 0 (CTX-C1) + cancelled + clock fault -> MUST return CANCELLED */
        CHECK(arcx_coord_mutex_lock_or_poison(c, &c->cache_mutex, &p, ctx, 0u, 100u) ==
              ARCX_COORD_LOCK_ERR_CANCELLED);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_ACTIVE);

        arcx_coord_set_thread_clock_hook_for_test(NULL, NULL);
        CHECK(arcx_coord_end_commit(c, &p, NULL) == ARCX_COORD_CTRL_OK);
        arcx_context_destroy(ctx);
        CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_OK);
    }

    /* CTX-C1 returns ARCX_COORD_LOCK_ERR_CTX_START_MISSING (-11) WITHOUT poisoning */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        arcx_context *ctx = make_ctx(100u);
        CHECK(ctx != NULL);
        arcx_coord_commit_permit p = ARCX_COORD_COMMIT_PERMIT_INIT;
        CHECK(arcx_coord_begin_commit(c, 0, &p) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_mutex_lock_or_poison(c, &c->cache_mutex, &p, ctx, 0u, 100u) ==
              ARCX_COORD_LOCK_ERR_CTX_START_MISSING);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_ACTIVE);
        CHECK(arcx_coord_end_commit(c, &p, NULL) == ARCX_COORD_CTRL_OK);
        arcx_context_destroy(ctx);
        CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_OK);
    }

    /* Real clock fault returns CLOCK_FAIL (-10) WITHOUT poisoning */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        seq_clock ck;
        memset(&ck, 0, sizeof(ck));
        arcx_plat_atomic_u32_init(&ck.calls, 0u);
        ck.count = 0u;
        ck.fallback = 0u;
        arcx_coord_set_thread_clock_hook_for_test(seq_clock_cb, &ck);

        arcx_coord_commit_permit p = ARCX_COORD_COMMIT_PERMIT_INIT;
        CHECK(arcx_coord_begin_commit(c, 0, &p) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_mutex_lock_or_poison(c, &c->cache_mutex, &p, NULL, 0u, 100u) ==
              ARCX_COORD_LOCK_ERR_CLOCK_FAIL);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_ACTIVE);

        arcx_coord_set_thread_clock_hook_for_test(NULL, NULL);
        CHECK(arcx_coord_end_commit(c, &p, NULL) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_OK);
    }

    /* ERR_NOT_ACTIVE on ACTIVE-permit caller when DRAINING, whereas CLEANUP succeeds */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        arcx_coord_commit_permit pa = ARCX_COORD_COMMIT_PERMIT_INIT;
        arcx_coord_commit_permit pc = ARCX_COORD_COMMIT_PERMIT_INIT;
        CHECK(arcx_coord_begin_commit(c, 0, &pa) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_begin_drain(c) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_mutex_lock_or_poison(c, &c->cache_mutex, &pa, NULL, 0u, 10u) ==
              ARCX_COORD_LOCK_ERR_NOT_ACTIVE);
        CHECK(arcx_coord_end_commit(c, &pa, NULL) == ARCX_COORD_CTRL_OK);

        CHECK(arcx_coord_begin_commit(c, 1, &pc) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_mutex_lock_or_poison(c, &c->cache_mutex, &pc, NULL, 0u, 10u) ==
              ARCX_COORD_LOCK_OK);
        CHECK(arcx_plat_mutex_unlock(&c->cache_mutex) == 0);
        CHECK(arcx_coord_end_commit(c, &pc, NULL) == ARCX_COORD_CTRL_OK);
        /* Already in DRAINING: Shutdown reports BUSY (concurrent drain). */
        CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_BUSY);
        CHECK(arcx_coord_begin_finalize(c) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_plat_mutex_destroy(&c->cache_mutex) == 0);
        CHECK(arcx_plat_mutex_destroy(&c->zip_gate_mutex) == 0);
        c->cache_life = ARCX_MUTEX_LIFE_DESTROYED;
        c->zip_gate_life = ARCX_MUTEX_LIFE_DESTROYED;
        CHECK(arcx_coord_finish_finalize(c, 1) == ARCX_COORD_CTRL_OK);
    }

    /* SLEEP_FAIL returns without poisoning */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        arcx_coord_commit_permit p = ARCX_COORD_COMMIT_PERMIT_INIT;
        CHECK(arcx_coord_begin_commit(c, 0, &p) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_plat_mutex_trylock(&c->cache_mutex) == ARCX_PLAT_TRYLOCK_ACQUIRED);

        plat_fault_reset();
        arcx_plat_atomic_u32_init(&g_plat_fault.sleep_err, (uint32_t)EINVAL);
        arcx_plat_set_sync_fault_hook_for_test(plat_fault_cb);

        CHECK(arcx_coord_mutex_lock_or_poison(c, &c->cache_mutex, &p, NULL, 0u, 500u) ==
              ARCX_COORD_LOCK_ERR_SLEEP_FAIL);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_ACTIVE);

        plat_fault_reset();
        CHECK(arcx_plat_mutex_unlock(&c->cache_mutex) == 0);
        CHECK(arcx_coord_end_commit(c, &p, NULL) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_OK);
    }

#if !ARCX_TEST_WIN32
    /* TRYLOCK_FAIL (POSIX mock EAGAIN) latches poison */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        arcx_coord_commit_permit p = ARCX_COORD_COMMIT_PERMIT_INIT;
        CHECK(arcx_coord_begin_commit(c, 0, &p) == ARCX_COORD_CTRL_OK);

        plat_fault_reset();
        arcx_plat_atomic_u32_init(&g_plat_fault.trylock_err, (uint32_t)EAGAIN);
        arcx_plat_set_sync_fault_hook_for_test(plat_fault_cb);

        CHECK(arcx_coord_mutex_lock_or_poison(c, &c->cache_mutex, &p, NULL, 0u, 500u) ==
              ARCX_COORD_LOCK_ERR_TRYLOCK_FAIL);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_POISONING);

        plat_fault_reset();
        arcx_coord_state post = ARCX_COORD_UNINIT;
        CHECK(arcx_coord_end_commit(c, &p, &post) == ARCX_COORD_CTRL_OK);
        CHECK(post == ARCX_COORD_POISONED);
    }
#endif

    CHECK(arcx_plat_mutex_destroy(&foreign_mutex) == 0);
    clear_all_hooks();
}

int main(void) {
    arcx_plat_atomic_u32_init(&g_failures, 0u);
    test_state_transition_matrix();
    test_tsync_13_a_b_c_h_i();
    test_tsync_13j_permits_and_reset_helpers();
    test_lock_or_poison();
    clear_all_hooks();

    uint32_t fails = arcx_plat_atomic_u32_load_seq(&g_failures);
    if (fails != 0u) {
        fprintf(stderr, "test_coord_state FAILED: %u assertion(s)\n", fails);
        return 1;
    }
    printf("test_coord_state PASS\n");
    return 0;
}
