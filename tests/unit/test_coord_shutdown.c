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
#define TEST_POOL_CAP    64u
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

/* Fast thread-scoped clock to avoid sleeping 5 real seconds in timeout tests. */
typedef struct fast_clock {
    arcx_plat_atomic_u32 calls;
    uint32_t jump_after;
    uint32_t fail_on_call; /* 1-based; 0 = disabled */
    uint64_t base_ns;
    uint64_t jump_ns;
} fast_clock;

static uint64_t fast_clock_cb(void *user_data) {
    fast_clock *ck = (fast_clock *)user_data;
    uint32_t n = arcx_plat_atomic_u32_inc_seq(&ck->calls);
    if (ck->fail_on_call != 0u && n == ck->fail_on_call) {
        return 0u;
    }
    if (ck->jump_after != 0u && n > ck->jump_after) {
        return ck->base_ns + ck->jump_ns;
    }
    return ck->base_ns + (uint64_t)n * UINT64_C(1000000);
}

static void fast_clock_init(fast_clock *ck, uint32_t jump_after, uint64_t jump_ms) {
    arcx_plat_atomic_u32_init(&ck->calls, 0u);
    ck->jump_after = jump_after;
    ck->fail_on_call = 0u;
    ck->base_ns = UINT64_C(1000) * UINT64_C(1000000);
    ck->jump_ns = jump_ms * UINT64_C(1000000);
}

/* Pause gate */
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
    if (point != g->target || (g->coord != NULL && c != g->coord)) {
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

/* Role/phase mutex fault hook plan */
typedef struct mfault_plan {
    int enabled;
    arcx_coord_mutex_role role;
    arcx_coord_fault_phase phase;
    int rc;
    arcx_os_error_domain domain;
    int64_t os_code;
} mfault_plan;

static int mfault_cb(
    arcx_coord_mutex_role role,
    arcx_coord_fault_phase phase,
    uint32_t call_ordinal,
    int *out_rc,
    arcx_os_error_domain *out_domain,
    int64_t *out_os_code,
    void *user_data
) {
    (void)call_ordinal;
    mfault_plan *p = (mfault_plan *)user_data;
    if (p->enabled && role == p->role && phase == p->phase) {
        *out_rc = p->rc;
        *out_domain = p->domain;
        *out_os_code = p->os_code;
        return 1;
    }
    return 0;
}

/* Platform fault hook for POSIX Reset/Sleep tests */
typedef struct plat_fault_state {
    arcx_plat_atomic_u32 sleep_err;
    arcx_plat_atomic_u32 mutex_init_err;
    arcx_plat_atomic_u32 mutex_init_skip;
    arcx_plat_atomic_u32 mutex_attr_destroy_err;
    arcx_plat_atomic_u32 mutex_attr_destroy_skip;
    arcx_plat_atomic_u32 mutex_destroy_err;
    arcx_plat_atomic_u32 mutex_destroy_skip;
} plat_fault_state;

static plat_fault_state g_pf;

static void pf_reset(void) {
    arcx_plat_set_sync_fault_hook_for_test(NULL);
    arcx_plat_atomic_u32_init(&g_pf.sleep_err, 0u);
    arcx_plat_atomic_u32_init(&g_pf.mutex_init_err, 0u);
    arcx_plat_atomic_u32_init(&g_pf.mutex_init_skip, 0u);
    arcx_plat_atomic_u32_init(&g_pf.mutex_attr_destroy_err, 0u);
    arcx_plat_atomic_u32_init(&g_pf.mutex_attr_destroy_skip, 0u);
    arcx_plat_atomic_u32_init(&g_pf.mutex_destroy_err, 0u);
    arcx_plat_atomic_u32_init(&g_pf.mutex_destroy_skip, 0u);
}

static int maybe_fire(arcx_plat_atomic_u32 *err_a, arcx_plat_atomic_u32 *skip_a, int *out_err) {
    uint32_t e = arcx_plat_atomic_u32_load_seq(err_a);
    if (e == 0u) {
        return 0;
    }
    if (skip_a != NULL) {
        uint32_t sk = arcx_plat_atomic_u32_load_seq(skip_a);
        if (sk > 0u) {
            uint32_t exp = sk;
            (void)arcx_plat_atomic_u32_cas_seq(skip_a, &exp, sk - 1u);
            return 0;
        }
    }
    *out_err = (int)e;
    return 1;
}

static int pf_cb(arcx_plat_sync_fault_op op, uint32_t call_ordinal, int *out_err) {
    (void)call_ordinal;
    if (op == ARCX_PLAT_FAULT_WAIT_SLICE) {
        return maybe_fire(&g_pf.sleep_err, NULL, out_err);
    }
    if (op == ARCX_PLAT_FAULT_MUTEX_INIT) {
        return maybe_fire(&g_pf.mutex_init_err, &g_pf.mutex_init_skip, out_err);
    }
    if (op == ARCX_PLAT_FAULT_MUTEX_ATTR_DESTROY) {
        return maybe_fire(&g_pf.mutex_attr_destroy_err, &g_pf.mutex_attr_destroy_skip, out_err);
    }
    if (op == ARCX_PLAT_FAULT_MUTEX_DESTROY) {
        return maybe_fire(&g_pf.mutex_destroy_err, &g_pf.mutex_destroy_skip, out_err);
    }
    return 0;
}

/* Helper thread running arcx_coord_shutdown with optional fast_clock */
typedef struct sd_thread_arg {
    arcx_backend_coordinator *c;
    fast_clock *ck;
    arcx_coord_status rc;
} sd_thread_arg;

static int sd_thread_fn(void *arg) {
    sd_thread_arg *a = (sd_thread_arg *)arg;
    if (a->ck != NULL) {
        arcx_coord_set_thread_clock_hook_for_test(fast_clock_cb, a->ck);
    }
    a->rc = arcx_coord_shutdown(a->c);
    arcx_coord_set_thread_clock_hook_for_test(NULL, NULL);
    return 0;
}

/* Helper: reset diag snapshot equality */
static int reset_slot_eq(const arcx_coord_reset_err_slot *a, const arcx_coord_reset_err_slot *b) {
    return a->mutex_role == b->mutex_role &&
           a->rc == b->rc &&
           a->domain == b->domain &&
           a->os_code == b->os_code &&
           a->attr_cleanup_unconfirmed == b->attr_cleanup_unconfirmed;
}

static int reset_diag_eq(const arcx_coord_reset_diag *a, const arcx_coord_reset_diag *b) {
    return reset_slot_eq(&a->primary_init_error, &b->primary_init_error) &&
           reset_slot_eq(&a->secondary_init_error, &b->secondary_init_error) &&
           reset_slot_eq(&a->rollback_destroy_error, &b->rollback_destroy_error);
}

static int destroy_diag_eq(const arcx_coord_destroy_diag *a, const arcx_coord_destroy_diag *b) {
    return a->rc == b->rc && a->domain == b->domain && a->os_code == b->os_code;
}

/* ==========================================================================
 * 1. Basics, STEP0, J, K
 * ========================================================================== */
static void test_sd_basics_step0_j_k(void) {
    clear_all_hooks();
    pf_reset();

    /* c == NULL & UNINIT -> INVALID_ARG; DESTROYED -> OK */
    CHECK(arcx_coord_shutdown(NULL) == ARCX_COORD_STATUS_INVALID_ARG);
    {
        arcx_backend_coordinator *c = alloc_coord(0);
        CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_INVALID_ARG);
        CHECK(arcx_coord_init_activate(c) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_OK);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_DESTROYED);
        arcx_coord_reset_test_counters_for_test(c);
        CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_OK);
        arcx_coord_test_counters cnt;
        arcx_coord_get_test_counters_for_test(c, &cnt);
        CHECK(cnt.cache_destroy_count == 0u && cnt.zip_destroy_count == 0u);
    }

    /* T-SYNC-13-SD-STEP0: active permit blocks Step 1/2 locking completely */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        arcx_coord_reset_test_counters_for_test(c);
        arcx_coord_commit_permit p = ARCX_COORD_COMMIT_PERMIT_INIT;
        CHECK(arcx_coord_begin_commit(c, 0, &p) == ARCX_COORD_CTRL_OK);

        fast_clock ck;
        fast_clock_init(&ck, 3u, 5001u);
        arcx_coord_set_thread_clock_hook_for_test(fast_clock_cb, &ck);
        CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_BUSY);
        arcx_coord_set_thread_clock_hook_for_test(NULL, NULL);

        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_QUARANTINED);
        CHECK(arcx_coord_get_quarantine_reason_for_test(c) == ARCX_COORD_QREASON_SHUTDOWN_TIMEOUT);
        CHECK(arcx_coord_get_commits_for_test(c) == 1u);
        arcx_coord_test_counters cnt;
        arcx_coord_get_test_counters_for_test(c, &cnt);
        CHECK(cnt.cache_lock_attempts == 0u);
        CHECK(cnt.zip_lock_attempts == 0u);
        CHECK(cnt.cache_destroy_count == 0u);
        CHECK(cnt.zip_destroy_count == 0u);

        CHECK(arcx_coord_end_commit(c, &p, NULL) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_get_commits_for_test(c) == 0u);
    }

    /* T-SYNC-13-SD-J: (1) budget != 0, (2) in_flight != 0, (3) budget -> 0 drain_seq delta */
    {
        arcx_backend_coordinator *c1 = alloc_coord(1);
        int acq = 0;
        CHECK(arcx_coord_budget_try_reserve(c1, UINT64_C(4096), NULL, 0u, &acq) == ARCX_COORD_STATUS_OK);
        CHECK(acq == 1);

        fast_clock ck;
        fast_clock_init(&ck, 3u, 5001u);
        arcx_coord_set_thread_clock_hook_for_test(fast_clock_cb, &ck);
        CHECK(arcx_coord_shutdown(c1) == ARCX_COORD_STATUS_BUSY);
        arcx_coord_set_thread_clock_hook_for_test(NULL, NULL);
        CHECK(arcx_coord_get_state_for_test(c1) == ARCX_COORD_QUARANTINED);
        CHECK(arcx_coord_get_quarantine_reason_for_test(c1) == ARCX_COORD_QREASON_SHUTDOWN_TIMEOUT);

        /* in_flight != 0 */
        arcx_backend_coordinator *c2 = alloc_coord(1);
        arcx_coord_in_flight_slot slot;
        memset(&slot, 0, sizeof(slot));
        slot.cache_key_hash = UINT64_C(0x1111);
        slot.start_epoch = UINT64_C(1);
        slot.in_use = 1u;
        arcx_coord_seed_state s;
        memset(&s, 0, sizeof(s));
        s.set_cache_domain = 1u;
        s.in_flight_count = 1u;
        s.seed_slot_count = 1u;
        s.seed_slots = &slot;
        arcx_coord_seed_state_for_test(c2, &s);

        fast_clock_init(&ck, 3u, 5001u);
        arcx_coord_set_thread_clock_hook_for_test(fast_clock_cb, &ck);
        CHECK(arcx_coord_shutdown(c2) == ARCX_COORD_STATUS_BUSY);
        arcx_coord_set_thread_clock_hook_for_test(NULL, NULL);
        CHECK(arcx_coord_get_state_for_test(c2) == ARCX_COORD_QUARANTINED);

        /* budget != 0 -> 0 with drain_seq delta */
        arcx_backend_coordinator *c3 = alloc_coord(1);
        acq = 0;
        CHECK(arcx_coord_budget_try_reserve(c3, UINT64_C(4096), NULL, 0u, &acq) == ARCX_COORD_STATUS_OK);
        CHECK(acq == 1);
        uint32_t sf0 = 0u, zg0 = 0u, d0 = 0u;
        arcx_coord_get_seq_values_for_test(c3, &sf0, &zg0, &d0);
        CHECK(arcx_coord_budget_release(c3, UINT64_C(4096)) == ARCX_COORD_STATUS_OK);
        uint32_t sf1 = 0u, zg1 = 0u, d1 = 0u;
        arcx_coord_get_seq_values_for_test(c3, &sf1, &zg1, &d1);
        CHECK(d1 != d0);
        CHECK(arcx_coord_shutdown(c3) == ARCX_COORD_STATUS_OK);
        CHECK(arcx_coord_get_state_for_test(c3) == ARCX_COORD_DESTROYED);
    }

    /* T-SYNC-13-SD-K: waiters == 0, busy == 1 -> release verifies d1 != d0 */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        CHECK(arcx_coord_zip_gate_acquire(c, NULL, 0u, 1000u) == ARCX_COORD_STATUS_OK);
        uint32_t sf0 = 0u, zg0 = 0u, d0 = 0u;
        arcx_coord_get_seq_values_for_test(c, &sf0, &zg0, &d0);
        CHECK(arcx_coord_zip_gate_release(c) == ARCX_COORD_STATUS_OK);
        uint32_t sf1 = 0u, zg1 = 0u, d1 = 0u;
        arcx_coord_get_seq_values_for_test(c, &sf1, &zg1, &d1);
        CHECK(d1 != d0);
        CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_OK);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_DESTROYED);
    }

    /* SHUTDOWN_SLEEP_ERROR -> INTERNAL (not BUSY, not poisoned) */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        arcx_coord_commit_permit p = ARCX_COORD_COMMIT_PERMIT_INIT;
        CHECK(arcx_coord_begin_commit(c, 0, &p) == ARCX_COORD_CTRL_OK);
        pf_reset();
        arcx_plat_atomic_u32_init(&g_pf.sleep_err, (uint32_t)EINVAL);
        arcx_plat_set_sync_fault_hook_for_test(pf_cb);

        CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_INTERNAL);
        pf_reset();
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_QUARANTINED);
        CHECK(arcx_coord_get_quarantine_reason_for_test(c) == ARCX_COORD_QREASON_SHUTDOWN_SLEEP_ERROR);
        CHECK(arcx_coord_end_commit(c, &p, NULL) == ARCX_COORD_CTRL_OK);
    }

    /* CLOCK_ERROR at start of Shutdown */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        fast_clock ck;
        fast_clock_init(&ck, 0u, 0u);
        ck.fail_on_call = 1u;
        arcx_coord_set_thread_clock_hook_for_test(fast_clock_cb, &ck);
        CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_INTERNAL);
        arcx_coord_set_thread_clock_hook_for_test(NULL, NULL);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_QUARANTINED);
        CHECK(arcx_coord_get_quarantine_reason_for_test(c) == ARCX_COORD_QREASON_CLOCK_ERROR);
    }
}

/* ==========================================================================
 * 2. L1, L2, M
 * ========================================================================== */
typedef struct l1_worker_arg {
    arcx_backend_coordinator *c;
    arcx_coord_lock_status lock_rc;
} l1_worker_arg;

static int l1_worker_fn(void *arg) {
    l1_worker_arg *a = (l1_worker_arg *)arg;
    arcx_coord_commit_permit p = ARCX_COORD_COMMIT_PERMIT_INIT;
    if (arcx_coord_begin_commit(a->c, 0, &p) != ARCX_COORD_CTRL_OK) {
        return 1;
    }
    a->lock_rc = arcx_coord_mutex_lock_or_poison(
        a->c, &a->c->cache_mutex, &p, NULL, 0u, ARCX_COORD_LOCK_MAX_WAIT_MS
    );
    if (a->lock_rc == ARCX_COORD_LOCK_OK) {
        (void)arcx_plat_mutex_unlock(&a->c->cache_mutex);
    }
    (void)arcx_coord_end_commit(a->c, &p, NULL);
    return 0;
}

static void test_sd_l_m(void) {
    clear_all_hooks();

    /* 13-SD-L1: BEFORE_TRYLOCK pause vs Shutdown */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        pause_gate g;
        pause_gate_init(&g, c, ARCX_COORD_PAUSE_BEFORE_TRYLOCK, 1);
        arcx_coord_set_pause_hook_for_test(pause_gate_cb, &g);

        l1_worker_arg wa;
        memset(&wa, 0, sizeof(wa));
        wa.c = c;
        test_thread wt;
        CHECK(test_thread_start(&wt, l1_worker_fn, &wa) == 0);
        CHECK(wait_flag_until_nonzero(&g.hit, TEST_WATCHDOG_MS) == 1);

        fast_clock ck;
        fast_clock_init(&ck, 0u, 0u);
        sd_thread_arg sa;
        sa.c = c;
        sa.ck = &ck;
        sa.rc = ARCX_COORD_STATUS_INTERNAL;
        test_thread st;
        CHECK(test_thread_start(&st, sd_thread_fn, &sa) == 0);

        /* Wait until Shutdown flips state to DRAINING while worker holds permit */
        uint64_t start = arcx_plat_monotonic_now_ns();
        while (arcx_coord_get_state_for_test(c) != ARCX_COORD_DRAINING) {
            uint64_t now = arcx_plat_monotonic_now_ns();
            if (now == 0u || now < start || (now - start) / UINT64_C(1000000) >= TEST_WATCHDOG_MS) {
                break;
            }
            arcx_plat_thread_yield();
        }
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_DRAINING);
        CHECK(arcx_coord_get_commits_for_test(c) == 1u);

        arcx_plat_atomic_u32_inc_seq(&g.release);
        int wrc = -1, src = -1;
        CHECK(test_thread_join(&wt, &wrc) == 0 && wrc == 0);
        CHECK(test_thread_join(&st, &src) == 0 && src == 0);
        arcx_coord_set_pause_hook_for_test(NULL, NULL);

        CHECK(wa.lock_rc == ARCX_COORD_LOCK_ERR_NOT_ACTIVE);
        CHECK(sa.rc == ARCX_COORD_STATUS_OK);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_DESTROYED);

        /* 13-SD-L2: post-join Reset smoke */
        CHECK(arcx_coord_reset_after_external_join(c) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_UNINIT);
        CHECK(arcx_coord_init_activate(c) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_OK);
    }

    /* 13-SD-M: AFTER_STEP2_BEFORE_STEP3 paused while new CLEANUP permit enters */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        pause_gate g;
        pause_gate_init(&g, c, ARCX_COORD_PAUSE_AFTER_STEP2_BEFORE_STEP3, 1);
        arcx_coord_set_pause_hook_for_test(pause_gate_cb, &g);

        sd_thread_arg sa;
        sa.c = c;
        sa.ck = NULL;
        sa.rc = ARCX_COORD_STATUS_INTERNAL;
        test_thread st;
        CHECK(test_thread_start(&st, sd_thread_fn, &sa) == 0);
        CHECK(wait_flag_until_nonzero(&g.hit, TEST_WATCHDOG_MS) == 1);

        arcx_coord_commit_permit pc = ARCX_COORD_COMMIT_PERMIT_INIT;
        CHECK(arcx_coord_begin_commit(c, 1, &pc) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_get_commits_for_test(c) == 1u);
        /* Direct begin_finalize must fail while CLEANUP permit is held */
        CHECK(arcx_coord_begin_finalize(c) != ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_DRAINING);

        CHECK(arcx_coord_end_commit(c, &pc, NULL) == ARCX_COORD_CTRL_OK);
        arcx_plat_atomic_u32_inc_seq(&g.release);
        int src = -1;
        CHECK(test_thread_join(&st, &src) == 0 && src == 0);
        arcx_coord_set_pause_hook_for_test(NULL, NULL);

        CHECK(sa.rc == ARCX_COORD_STATUS_OK);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_DESTROYED);
    }
}

/* ==========================================================================
 * 3. 13-SD-N (partial destroy, Order 1, Order 2, repeat Shutdown, EBUSY vs non-EBUSY)
 * ========================================================================== */
static void test_sd_n_partial_destroy(void) {
    clear_all_hooks();

    /* First lock (cache_mutex) fails -> stops immediately, zip stays LIVE */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        arcx_coord_reset_test_counters_for_test(c);
        mfault_plan plan;
        memset(&plan, 0, sizeof(plan));
        plan.enabled = 1;
        plan.role = ARCX_COORD_MUTEX_CACHE;
        plan.phase = ARCX_COORD_FAULT_PHASE_SHUTDOWN_DESTROY;
        plan.rc = -1;
#if ARCX_TEST_WIN32
        plan.domain = ARCX_OS_ERR_DOMAIN_WIN32_ERROR;
        plan.os_code = (int64_t)ERROR_INVALID_PARAMETER;
#else
        plan.domain = ARCX_OS_ERR_DOMAIN_POSIX_ERRNO;
        plan.os_code = (int64_t)EBUSY;
#endif
        arcx_coord_set_mutex_fault_hook_for_test(mfault_cb, &plan);
        arcx_coord_status rc = arcx_coord_shutdown(c);
        arcx_coord_set_mutex_fault_hook_for_test(NULL, NULL);

#if ARCX_TEST_WIN32
        CHECK(rc == ARCX_COORD_STATUS_INTERNAL);
#else
        CHECK(rc == ARCX_COORD_STATUS_BUSY);
#endif
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_QUARANTINED);
        CHECK(arcx_coord_get_quarantine_reason_for_test(c) == ARCX_COORD_QREASON_PARTIAL_DESTROY_FAILED);

        uint8_t ci = 0u, zi = 0u;
        arcx_mutex_life cl = ARCX_MUTEX_LIFE_LIVE, zl = ARCX_MUTEX_LIFE_LIVE;
        arcx_coord_get_mutex_status_for_test(c, &ci, &cl, &zi, &zl);
        CHECK(ci == 1u && cl == ARCX_MUTEX_LIFE_DESTROY_FAILED);
        CHECK(zi == 1u && zl == ARCX_MUTEX_LIFE_LIVE);

        arcx_coord_test_counters cnt;
        arcx_coord_get_test_counters_for_test(c, &cnt);
        CHECK(cnt.cache_destroy_count == 1u && cnt.zip_destroy_count == 0u);

        /* Repeat Shutdown executes 0 destroys and returns sticky status */
        CHECK(arcx_coord_shutdown(c) == rc);
        arcx_coord_get_test_counters_for_test(c, &cnt);
        CHECK(cnt.cache_destroy_count == 1u && cnt.zip_destroy_count == 0u);
        CHECK(cnt.post_destroy_op_count == 0u);
    }

    /* Order 1: cache OK, zip fail (non-EBUSY -> INTERNAL) */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        arcx_coord_reset_test_counters_for_test(c);
        mfault_plan plan;
        memset(&plan, 0, sizeof(plan));
        plan.enabled = 1;
        plan.role = ARCX_COORD_MUTEX_ZIP;
        plan.phase = ARCX_COORD_FAULT_PHASE_SHUTDOWN_DESTROY;
        plan.rc = -1;
        plan.domain = ARCX_OS_ERR_DOMAIN_POSIX_ERRNO;
        plan.os_code = (int64_t)EINVAL;
        arcx_coord_set_mutex_fault_hook_for_test(mfault_cb, &plan);
        CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_INTERNAL);
        arcx_coord_set_mutex_fault_hook_for_test(NULL, NULL);

        uint8_t ci = 0u, zi = 0u;
        arcx_mutex_life cl = ARCX_MUTEX_LIFE_LIVE, zl = ARCX_MUTEX_LIFE_LIVE;
        arcx_coord_get_mutex_status_for_test(c, &ci, &cl, &zi, &zl);
        CHECK(ci == 0u && cl == ARCX_MUTEX_LIFE_DESTROYED);
        CHECK(zi == 1u && zl == ARCX_MUTEX_LIFE_DESTROY_FAILED);

        arcx_coord_test_counters cnt;
        arcx_coord_get_test_counters_for_test(c, &cnt);
        CHECK(cnt.cache_destroy_count == 1u && cnt.zip_destroy_count == 1u);
    }

    /* Order 2: destroy_order_hook ZIP_FIRST (zip OK, cache fail) */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        arcx_coord_reset_test_counters_for_test(c);
        arcx_coord_set_destroy_order_hook_for_test(ARCX_COORD_DESTROY_ORDER_ZIP_FIRST);
        mfault_plan plan;
        memset(&plan, 0, sizeof(plan));
        plan.enabled = 1;
        plan.role = ARCX_COORD_MUTEX_CACHE;
        plan.phase = ARCX_COORD_FAULT_PHASE_SHUTDOWN_DESTROY;
        plan.rc = -1;
        plan.domain = ARCX_OS_ERR_DOMAIN_POSIX_ERRNO;
        plan.os_code = (int64_t)EPERM;
        arcx_coord_set_mutex_fault_hook_for_test(mfault_cb, &plan);
        CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_INTERNAL);
        arcx_coord_set_mutex_fault_hook_for_test(NULL, NULL);
        arcx_coord_set_destroy_order_hook_for_test(ARCX_COORD_DESTROY_ORDER_CACHE_FIRST);

        uint8_t ci = 0u, zi = 0u;
        arcx_mutex_life cl = ARCX_MUTEX_LIFE_LIVE, zl = ARCX_MUTEX_LIFE_LIVE;
        arcx_coord_get_mutex_status_for_test(c, &ci, &cl, &zi, &zl);
        CHECK(zi == 0u && zl == ARCX_MUTEX_LIFE_DESTROYED);
        CHECK(ci == 1u && cl == ARCX_MUTEX_LIFE_DESTROY_FAILED);
    }
}

/* ==========================================================================
 * 4. 13-SD-O (O1..O4) & Q1..Q4, Q6
 * ========================================================================== */
static void test_sd_o_and_q(void) {
    clear_all_hooks();

    /* O1: DRAINING -> POISONING/POISONED */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        CHECK(arcx_coord_begin_drain(c) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_latch_poison(c) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_POISONED);
        CHECK(arcx_coord_try_quarantine(c) == ARCX_COORD_CTRL_ERR_ALREADY_STATE);
        CHECK(arcx_coord_begin_drain(c) != ARCX_COORD_CTRL_OK);
    }

    /* O2 & O3: POISONING / POISONED -> Shutdown returns INTERNAL, 0 destroys, 0 try_quarantine */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        arcx_coord_reset_test_counters_for_test(c);
        seed_ctrl(c, ARCX_COORD_POISONING, 1u);
        CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_INTERNAL);
        arcx_coord_test_counters cnt;
        arcx_coord_get_test_counters_for_test(c, &cnt);
        CHECK(cnt.cache_destroy_count == 0u && cnt.zip_destroy_count == 0u);
        CHECK(cnt.try_quarantine_count == 0u);

        seed_ctrl(c, ARCX_COORD_POISONED, 0u);
        CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_INTERNAL);
        arcx_coord_get_test_counters_for_test(c, &cnt);
        CHECK(cnt.try_quarantine_count == 0u);
    }

    /* O4: BEFORE_BEGIN_FINALIZE (Poison wins) & BEFORE_FINISH_FINALIZE (FINALIZING immutable) */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        pause_gate g;
        pause_gate_init(&g, c, ARCX_COORD_PAUSE_BEFORE_BEGIN_FINALIZE, 1);
        arcx_coord_set_pause_hook_for_test(pause_gate_cb, &g);

        sd_thread_arg sa;
        sa.c = c;
        sa.ck = NULL;
        sa.rc = ARCX_COORD_STATUS_OK;
        test_thread st;
        CHECK(test_thread_start(&st, sd_thread_fn, &sa) == 0);
        CHECK(wait_flag_until_nonzero(&g.hit, TEST_WATCHDOG_MS) == 1);

        CHECK(arcx_coord_latch_poison(c) == ARCX_COORD_CTRL_OK);
        arcx_plat_atomic_u32_inc_seq(&g.release);
        int src = -1;
        CHECK(test_thread_join(&st, &src) == 0 && src == 0);
        arcx_coord_set_pause_hook_for_test(NULL, NULL);
        CHECK(sa.rc == ARCX_COORD_STATUS_INTERNAL);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_POISONED);
    }
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        pause_gate g;
        pause_gate_init(&g, c, ARCX_COORD_PAUSE_BEFORE_FINISH_FINALIZE, 1);
        arcx_coord_set_pause_hook_for_test(pause_gate_cb, &g);

        sd_thread_arg sa;
        sa.c = c;
        sa.ck = NULL;
        sa.rc = ARCX_COORD_STATUS_INTERNAL;
        test_thread st;
        CHECK(test_thread_start(&st, sd_thread_fn, &sa) == 0);
        CHECK(wait_flag_until_nonzero(&g.hit, TEST_WATCHDOG_MS) == 1);

        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_FINALIZING);
        CHECK(arcx_coord_latch_poison(c) == ARCX_COORD_CTRL_ERR_ALREADY_STATE);
        CHECK(arcx_coord_try_quarantine(c) == ARCX_COORD_CTRL_ERR_ALREADY_STATE);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_FINALIZING);

        arcx_plat_atomic_u32_inc_seq(&g.release);
        int src = -1;
        CHECK(test_thread_join(&st, &src) == 0 && src == 0);
        arcx_coord_set_pause_hook_for_test(NULL, NULL);
        CHECK(sa.rc == ARCX_COORD_STATUS_OK);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_DESTROYED);
    }

    /* Q1: BEFORE_TRYLOCK vs QUARANTINED -> lock_or_poison ERR_QUARANTINED, 0 writes */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        arcx_coord_reset_test_counters_for_test(c);
        pause_gate g;
        pause_gate_init(&g, c, ARCX_COORD_PAUSE_BEFORE_TRYLOCK, 1);
        arcx_coord_set_pause_hook_for_test(pause_gate_cb, &g);

        l1_worker_arg wa;
        memset(&wa, 0, sizeof(wa));
        wa.c = c;
        test_thread wt;
        CHECK(test_thread_start(&wt, l1_worker_fn, &wa) == 0);
        CHECK(wait_flag_until_nonzero(&g.hit, TEST_WATCHDOG_MS) == 1);

        CHECK(arcx_coord_begin_drain(c) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_latch_quarantine_reason(c, ARCX_COORD_QREASON_SHUTDOWN_TIMEOUT) ==
              ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_try_quarantine(c) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_QUARANTINED);

        arcx_plat_atomic_u32_inc_seq(&g.release);
        int wrc = -1;
        CHECK(test_thread_join(&wt, &wrc) == 0 && wrc == 0);
        arcx_coord_set_pause_hook_for_test(NULL, NULL);

        CHECK(wa.lock_rc == ARCX_COORD_LOCK_ERR_QUARANTINED);
        CHECK(arcx_coord_get_commits_for_test(c) == 0u);
        arcx_coord_test_counters cnt;
        arcx_coord_get_test_counters_for_test(c, &cnt);
        CHECK(cnt.shared_write_count == 0u);
        CHECK(cnt.cache_destroy_count == 0u);
    }

    /* Q4: Multiple held permits (ACTIVE + CLEANUP) drain cleanly under QUARANTINED */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        arcx_coord_commit_permit pa = ARCX_COORD_COMMIT_PERMIT_INIT;
        arcx_coord_commit_permit pc = ARCX_COORD_COMMIT_PERMIT_INIT;
        arcx_coord_commit_permit pn = ARCX_COORD_COMMIT_PERMIT_INIT;
        CHECK(arcx_coord_begin_commit(c, 0, &pa) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_begin_commit(c, 1, &pc) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_begin_drain(c) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_latch_quarantine_reason(c, ARCX_COORD_QREASON_SHUTDOWN_TIMEOUT) ==
              ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_try_quarantine(c) == ARCX_COORD_CTRL_OK);

        CHECK(arcx_coord_begin_commit(c, 0, &pn) == ARCX_COORD_CTRL_ERR_QUARANTINED);
        CHECK(arcx_coord_begin_commit(c, 1, &pn) == ARCX_COORD_CTRL_ERR_QUARANTINED);

        arcx_coord_state post = ARCX_COORD_UNINIT;
        CHECK(arcx_coord_end_commit(c, &pa, &post) == ARCX_COORD_CTRL_OK);
        CHECK(post == ARCX_COORD_QUARANTINED);
        CHECK(arcx_coord_end_commit(c, &pc, &post) == ARCX_COORD_CTRL_OK);
        CHECK(post == ARCX_COORD_QUARANTINED);
        CHECK(arcx_coord_get_commits_for_test(c) == 0u);
    }

    /* Q6: Quarantine vs Poison bidirectional CAS race */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        pause_gate g;
        pause_gate_init(&g, c, ARCX_COORD_PAUSE_BEFORE_TRY_QUARANTINE, 1);
        arcx_coord_set_pause_hook_for_test(pause_gate_cb, &g);

        fast_clock ck;
        fast_clock_init(&ck, 3u, 5001u);
        arcx_coord_commit_permit p = ARCX_COORD_COMMIT_PERMIT_INIT;
        CHECK(arcx_coord_begin_commit(c, 0, &p) == ARCX_COORD_CTRL_OK);

        sd_thread_arg sa;
        sa.c = c;
        sa.ck = &ck;
        sa.rc = ARCX_COORD_STATUS_OK;
        test_thread st;
        CHECK(test_thread_start(&st, sd_thread_fn, &sa) == 0);
        CHECK(wait_flag_until_nonzero(&g.hit, TEST_WATCHDOG_MS) == 1);

        /* Poison wins before try_quarantine executes */
        CHECK(arcx_coord_latch_poison(c) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_POISONING);
        arcx_plat_atomic_u32_inc_seq(&g.release);
        int src = -1;
        CHECK(test_thread_join(&st, &src) == 0 && src == 0);
        arcx_coord_set_pause_hook_for_test(NULL, NULL);

        CHECK(sa.rc == ARCX_COORD_STATUS_INTERNAL);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_POISONING);
        CHECK(arcx_coord_end_commit(c, &p, NULL) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_POISONED);
    }

    /* Q2: AFTER_LOCK_BEFORE_WRITE (holding cache_mutex) vs QUARANTINED */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        arcx_coord_commit_permit p = ARCX_COORD_COMMIT_PERMIT_INIT;
        CHECK(arcx_coord_begin_commit(c, 0, &p) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_mutex_lock_or_poison(c, &c->cache_mutex, &p, NULL, 0u, 0u) ==
              ARCX_COORD_LOCK_OK);
        uint32_t sf0 = 0u, zg0 = 0u, d0 = 0u;
        arcx_coord_get_seq_values_for_test(c, &sf0, &zg0, &d0);

        CHECK(arcx_coord_begin_drain(c) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_latch_quarantine_reason(c, ARCX_COORD_QREASON_SHUTDOWN_TIMEOUT) ==
              ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_try_quarantine(c) == ARCX_COORD_CTRL_OK);

        /* Resume bounded critical section: unlock -> inc_seq -> end_commit */
        CHECK(arcx_plat_mutex_unlock(&c->cache_mutex) == 0);
        uint32_t d1 = arcx_plat_atomic_u32_inc_seq(&c->drain_seq);
        CHECK(d1 != d0);
        arcx_coord_state post = ARCX_COORD_UNINIT;
        CHECK(arcx_coord_end_commit(c, &p, &post) == ARCX_COORD_CTRL_OK);
        CHECK(post == ARCX_COORD_QUARANTINED);
        CHECK(arcx_coord_get_commits_for_test(c) == 0u);
    }

    /* Q6b: Quarantine wins before latch_poison */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        arcx_coord_commit_permit p = ARCX_COORD_COMMIT_PERMIT_INIT;
        CHECK(arcx_coord_begin_commit(c, 0, &p) == ARCX_COORD_CTRL_OK);

        fast_clock ck;
        fast_clock_init(&ck, 3u, 5001u);
        arcx_coord_set_thread_clock_hook_for_test(fast_clock_cb, &ck);
        CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_BUSY);
        arcx_coord_set_thread_clock_hook_for_test(NULL, NULL);

        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_QUARANTINED);
        CHECK(arcx_coord_latch_poison(c) == ARCX_COORD_CTRL_ERR_ALREADY_STATE);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_QUARANTINED);
        CHECK(arcx_coord_end_commit(c, &p, NULL) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_get_commits_for_test(c) == 0u);
    }
}

/* ==========================================================================
 * 5. 13-SD-R1..R9 (Reset transactional semantics & diagnostic isolation)
 * ========================================================================== */
static void test_sd_reset_r1_to_r9(void) {
    clear_all_hooks();
    pf_reset();

    /* R1: clears in_flight_slots, qreason, seqs, diags; preserves test_cnt */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        arcx_coord_reset_test_counters_for_test(c);
        CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_OK);

        arcx_coord_in_flight_slot dirty_slot;
        memset(&dirty_slot, 0, sizeof(dirty_slot));
        dirty_slot.cache_key_hash = UINT64_C(0xCAFEBABE);
        dirty_slot.start_epoch = UINT64_C(42);
        dirty_slot.in_use = 1u;
        arcx_coord_seed_state s;
        memset(&s, 0, sizeof(s));
        s.set_seqs = 1u;
        s.sf_budget_seq = 5u;
        s.zip_gate_seq = 6u;
        s.drain_seq = 7u;
        s.set_cache_domain = 1u;
        s.probe_epoch = 99u;
        s.active_probe_budget_bytes = 1234u;
        s.in_flight_count = 1u;
        s.seed_slot_count = 1u;
        s.seed_slots = &dirty_slot;
        s.set_quarantine_reason = 1u;
        s.quarantine_reason = ARCX_COORD_QREASON_SHUTDOWN_TIMEOUT;
        arcx_coord_seed_state_for_test(c, &s);

        arcx_coord_test_counters before, after;
        arcx_coord_get_test_counters_for_test(c, &before);
        CHECK(arcx_coord_reset_after_external_join(c) == ARCX_COORD_CTRL_OK);
        arcx_coord_get_test_counters_for_test(c, &after);

        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_UNINIT);
        CHECK(arcx_coord_get_quarantine_reason_for_test(c) == ARCX_COORD_QREASON_NONE);
        uint32_t sf = 9u, zg = 9u, dr = 9u;
        arcx_coord_get_seq_values_for_test(c, &sf, &zg, &dr);
        CHECK(sf == 0u && zg == 0u && dr == 0u);
        CHECK(c->in_flight_slots[0].in_use == 0u);
        CHECK(c->in_flight_slots[0].cache_key_hash == 0u);
        CHECK(after.cache_destroy_count == before.cache_destroy_count);

        /* R8: immediate repeat Reset rejected; init_activate succeeds */
        CHECK(arcx_coord_reset_after_external_join(c) == ARCX_COORD_CTRL_ERR_NOT_ACTIVE);
        CHECK(arcx_coord_init_activate(c) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_OK);
    }

    /* R2: cache init clean fail (-1) -> stays (DESTROYED, 0), retryable -> R1 */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_OK);
        mfault_plan plan;
        memset(&plan, 0, sizeof(plan));
        plan.enabled = 1;
        plan.role = ARCX_COORD_MUTEX_CACHE;
        plan.phase = ARCX_COORD_FAULT_PHASE_RESET_INIT;
        plan.rc = ARCX_PLAT_INIT_ERR_CLEAN;
        plan.domain = ARCX_OS_ERR_DOMAIN_POSIX_ERRNO;
        plan.os_code = (int64_t)ENOMEM;
        arcx_coord_set_mutex_fault_hook_for_test(mfault_cb, &plan);

        CHECK(arcx_coord_reset_after_external_join(c) == ARCX_COORD_CTRL_ERR_RESET_INIT_FAILED);
        arcx_coord_set_mutex_fault_hook_for_test(NULL, NULL);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_DESTROYED);

        /* R8 sequential retry succeeds */
        CHECK(arcx_coord_reset_after_external_join(c) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_UNINIT);
        CHECK(arcx_coord_init_activate(c) == ARCX_COORD_CTRL_OK);
        CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_OK);
    }

    /* R3: cache init -2 live rollback fail -> QUARANTINED */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_OK);
        mfault_plan plan;
        memset(&plan, 0, sizeof(plan));
        plan.enabled = 1;
        plan.role = ARCX_COORD_MUTEX_CACHE;
        plan.phase = ARCX_COORD_FAULT_PHASE_RESET_INIT;
        plan.rc = ARCX_PLAT_INIT_ERR_LIVE_ROLLBACK_FAILED;
        plan.domain = ARCX_OS_ERR_DOMAIN_POSIX_ERRNO;
        plan.os_code = (int64_t)EBUSY;
        arcx_coord_set_mutex_fault_hook_for_test(mfault_cb, &plan);

        CHECK(arcx_coord_reset_after_external_join(c) == ARCX_COORD_CTRL_ERR_RESET_QUARANTINED);
        arcx_coord_set_mutex_fault_hook_for_test(NULL, NULL);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_QUARANTINED);
        CHECK(arcx_coord_get_quarantine_reason_for_test(c) == ARCX_COORD_QREASON_RESET_REINIT_FAILED);

        uint8_t ci = 0u, zi = 0u;
        arcx_mutex_life cl = ARCX_MUTEX_LIFE_LIVE, zl = ARCX_MUTEX_LIFE_LIVE;
        arcx_coord_get_mutex_status_for_test(c, &ci, &cl, &zi, &zl);
        CHECK(ci == 1u && cl == ARCX_MUTEX_LIFE_DESTROY_FAILED);
        CHECK(zi == 0u && zl == ARCX_MUTEX_LIFE_DESTROYED);
    }

    /* R4: cache OK, zip -1 clean, rollback cache OK -> stays DESTROYED */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_OK);
        mfault_plan plan;
        memset(&plan, 0, sizeof(plan));
        plan.enabled = 1;
        plan.role = ARCX_COORD_MUTEX_ZIP;
        plan.phase = ARCX_COORD_FAULT_PHASE_RESET_INIT;
        plan.rc = ARCX_PLAT_INIT_ERR_CLEAN;
        plan.domain = ARCX_OS_ERR_DOMAIN_POSIX_ERRNO;
        plan.os_code = (int64_t)EAGAIN;
        arcx_coord_set_mutex_fault_hook_for_test(mfault_cb, &plan);

        CHECK(arcx_coord_reset_after_external_join(c) == ARCX_COORD_CTRL_ERR_RESET_INIT_FAILED);
        arcx_coord_set_mutex_fault_hook_for_test(NULL, NULL);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_DESTROYED);

        arcx_coord_reset_diag rd;
        arcx_coord_get_reset_diag_for_test(c, &rd);
        CHECK(rd.primary_init_error.mutex_role == ARCX_COORD_MUTEX_ZIP);
        CHECK(rd.rollback_destroy_error.rc == 0);
    }

    /* R5 & R9: POSIX Branch C + independent rollback destroy error */
#if !ARCX_TEST_WIN32
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_OK);
        pf_reset();
        arcx_plat_atomic_u32_init(&g_pf.mutex_init_skip, 1u); /* let cache init succeed */
        arcx_plat_atomic_u32_init(&g_pf.mutex_init_err, (uint32_t)EAGAIN);
        arcx_plat_atomic_u32_init(&g_pf.mutex_attr_destroy_skip, 1u); /* let cache attr_destroy succeed */
        arcx_plat_atomic_u32_init(&g_pf.mutex_attr_destroy_err, (uint32_t)EIO);
        arcx_plat_atomic_u32_init(&g_pf.mutex_destroy_err, (uint32_t)EBUSY);
        arcx_plat_set_sync_fault_hook_for_test(pf_cb);

        CHECK(arcx_coord_reset_after_external_join(c) == ARCX_COORD_CTRL_ERR_RESET_QUARANTINED);
        pf_reset();
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_QUARANTINED);

        arcx_coord_reset_diag rd;
        arcx_coord_get_reset_diag_for_test(c, &rd);
        CHECK(rd.primary_init_error.mutex_role == ARCX_COORD_MUTEX_ZIP);
        CHECK(rd.primary_init_error.os_code == (int64_t)EAGAIN);
        CHECK(rd.secondary_init_error.os_code == (int64_t)EIO);
        CHECK(rd.secondary_init_error.attr_cleanup_unconfirmed == 1u);
        CHECK(rd.rollback_destroy_error.mutex_role == ARCX_COORD_MUTEX_CACHE);
        CHECK(rd.rollback_destroy_error.os_code == (int64_t)EBUSY);
        CHECK(rd.rollback_destroy_error.attr_cleanup_unconfirmed == 0u);
    }

    /* R6: cache OK, zip -2 live rollback fail (sub-case rollback cache OK) */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        CHECK(arcx_coord_shutdown(c) == ARCX_COORD_STATUS_OK);
        mfault_plan plan;
        memset(&plan, 0, sizeof(plan));
        plan.enabled = 1;
        plan.role = ARCX_COORD_MUTEX_ZIP;
        plan.phase = ARCX_COORD_FAULT_PHASE_RESET_INIT;
        plan.rc = ARCX_PLAT_INIT_ERR_LIVE_ROLLBACK_FAILED;
        plan.domain = ARCX_OS_ERR_DOMAIN_POSIX_ERRNO;
        plan.os_code = (int64_t)EBUSY;
        arcx_coord_set_mutex_fault_hook_for_test(mfault_cb, &plan);

        CHECK(arcx_coord_reset_after_external_join(c) == ARCX_COORD_CTRL_ERR_RESET_QUARANTINED);
        arcx_coord_set_mutex_fault_hook_for_test(NULL, NULL);
        CHECK(arcx_coord_get_state_for_test(c) == ARCX_COORD_QUARANTINED);
        CHECK(arcx_coord_get_quarantine_reason_for_test(c) == ARCX_COORD_QREASON_RESET_REINIT_FAILED);

        uint8_t ci = 0u, zi = 0u;
        arcx_mutex_life cl = ARCX_MUTEX_LIFE_LIVE, zl = ARCX_MUTEX_LIFE_LIVE;
        arcx_coord_get_mutex_status_for_test(c, &ci, &cl, &zi, &zl);
        CHECK(ci == 0u && cl == ARCX_MUTEX_LIFE_DESTROYED);
        CHECK(zi == 1u && zl == ARCX_MUTEX_LIFE_DESTROY_FAILED);
    }
#endif

    /* R7: Invalid states + (DESTROYED, 1) + NULL slots with cap != 0 + 7-field snapshot equality */
    {
        arcx_backend_coordinator *c = alloc_coord(1);
        CHECK(arcx_coord_reset_after_external_join(NULL) == ARCX_COORD_CTRL_ERR_INVALID_ARG);

        /* Seed non-zero sentinels */
        arcx_coord_seed_state s;
        memset(&s, 0, sizeof(s));
        s.set_quarantine_reason = 1u;
        s.quarantine_reason = ARCX_COORD_QREASON_CLOCK_ERROR;
        s.set_destroy_diags = 1u;
        s.rc_cache_destroy.rc = -1;
        s.rc_cache_destroy.domain = ARCX_OS_ERR_DOMAIN_POSIX_ERRNO;
        s.rc_cache_destroy.os_code = 11;
        s.rc_zip_destroy.rc = -1;
        s.rc_zip_destroy.domain = ARCX_OS_ERR_DOMAIN_POSIX_ERRNO;
        s.rc_zip_destroy.os_code = 22;
        s.set_reset_diag = 1u;
        s.reset_diag.primary_init_error.mutex_role = ARCX_COORD_MUTEX_CACHE;
        s.reset_diag.primary_init_error.rc = -1;
        s.reset_diag.primary_init_error.os_code = 33;
        s.reset_diag.secondary_init_error.os_code = 44;
        s.reset_diag.rollback_destroy_error.os_code = 55;
        arcx_coord_seed_state_for_test(c, &s);

        arcx_coord_reset_diag rd0, rd1;
        arcx_coord_destroy_diag cd0, zd0, cd1, zd1;
        uint8_t ci0 = 0u, zi0 = 0u, ci1 = 0u, zi1 = 0u;
        arcx_mutex_life cl0 = ARCX_MUTEX_LIFE_LIVE, zl0 = ARCX_MUTEX_LIFE_LIVE;
        arcx_mutex_life cl1 = ARCX_MUTEX_LIFE_LIVE, zl1 = ARCX_MUTEX_LIFE_LIVE;
        arcx_coord_get_reset_diag_for_test(c, &rd0);
        arcx_coord_get_destroy_diags_for_test(c, &cd0, &zd0);
        arcx_coord_get_mutex_status_for_test(c, &ci0, &cl0, &zi0, &zl0);
        arcx_coord_quarantine_reason qr0 = arcx_coord_get_quarantine_reason_for_test(c);

        const arcx_coord_state bad_states[7] = {
            ARCX_COORD_UNINIT,
            ARCX_COORD_ACTIVE,
            ARCX_COORD_DRAINING,
            ARCX_COORD_POISONING,
            ARCX_COORD_POISONED,
            ARCX_COORD_QUARANTINED,
            ARCX_COORD_FINALIZING
        };
        for (size_t i = 0u; i < 7u; i++) {
            seed_ctrl(c, bad_states[i], (bad_states[i] == ARCX_COORD_POISONING) ? 1u : 0u);
            arcx_coord_ctrl_status rc = arcx_coord_reset_after_external_join(c);
            if (bad_states[i] == ARCX_COORD_POISONING || bad_states[i] == ARCX_COORD_POISONED) {
                CHECK(rc == ARCX_COORD_CTRL_ERR_POISONED);
            } else if (bad_states[i] == ARCX_COORD_QUARANTINED) {
                CHECK(rc == ARCX_COORD_CTRL_ERR_QUARANTINED);
            } else {
                CHECK(rc == ARCX_COORD_CTRL_ERR_NOT_ACTIVE);
            }
            arcx_coord_get_reset_diag_for_test(c, &rd1);
            arcx_coord_get_destroy_diags_for_test(c, &cd1, &zd1);
            arcx_coord_get_mutex_status_for_test(c, &ci1, &cl1, &zi1, &zl1);
            CHECK(reset_diag_eq(&rd0, &rd1));
            CHECK(destroy_diag_eq(&cd0, &cd1) && destroy_diag_eq(&zd0, &zd1));
            CHECK(ci0 == ci1 && zi0 == zi1 && cl0 == cl1 && zl0 == zl1);
            CHECK(arcx_coord_get_quarantine_reason_for_test(c) == qr0);
        }

        /* (DESTROYED, 1) rejected */
        seed_ctrl(c, ARCX_COORD_DESTROYED, 1u);
        CHECK(arcx_coord_reset_after_external_join(c) == ARCX_COORD_CTRL_ERR_NOT_ACTIVE);

        /* in_flight_slots == NULL && cap != 0 rejected */
        arcx_backend_coordinator *cb = alloc_coord(1);
        CHECK(arcx_coord_shutdown(cb) == ARCX_COORD_STATUS_OK);
        cb->in_flight_slots = NULL;
        cb->in_flight_cap = 4u;
        CHECK(arcx_coord_reset_after_external_join(cb) == ARCX_COORD_CTRL_ERR_NOT_ACTIVE);
    }
}

int main(void) {
    arcx_plat_atomic_u32_init(&g_failures, 0u);
    test_sd_basics_step0_j_k();
    test_sd_l_m();
    test_sd_n_partial_destroy();
    test_sd_o_and_q();
    test_sd_reset_r1_to_r9();
    clear_all_hooks();

    uint32_t fails = arcx_plat_atomic_u32_load_seq(&g_failures);
    if (fails != 0u) {
        fprintf(stderr, "test_coord_shutdown FAILED: %u assertion(s)\n", fails);
        return 1;
    }
    printf("test_coord_shutdown PASS\n");
    return 0;
}
