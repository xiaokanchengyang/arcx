#include "arcx/arcx.h"
#include "platform/platform.h"

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#if defined(_WIN32)
#  define ARCX_CKPT_TEST_WIN32 1
#else
#  define ARCX_CKPT_TEST_WIN32 0
#endif

static int g_failures = 0;

static void check_impl(int cond, const char *file, int line, const char *expr) {
    if (!cond) {
        fprintf(stderr, "FAIL [%s:%d]: %s\n", file, line, expr);
        g_failures += 1;
    }
}

#define CHECK(cond) check_impl((cond) ? 1 : 0, __FILE__, __LINE__, #cond)

/* ---- Deterministic monotonic clock test hook ---- */
static uint64_t g_fake_clock_ns = 0u;
static uint32_t g_fake_clock_calls = 0u;
static int g_fake_clock_set_err = 0;
static int g_fake_clock_err_val = 0;

static uint64_t fake_clock_reader(void) {
    g_fake_clock_calls += 1u;
    if (g_fake_clock_set_err != 0) {
#if ARCX_CKPT_TEST_WIN32
        SetLastError((DWORD)g_fake_clock_err_val);
#else
        errno = g_fake_clock_err_val;
#endif
    }
    return g_fake_clock_ns;
}

static void reset_clock_hook_state(uint64_t now_ns, int set_err, int err_val) {
    g_fake_clock_ns = now_ns;
    g_fake_clock_calls = 0u;
    g_fake_clock_set_err = set_err;
    g_fake_clock_err_val = err_val;
}

static void dirty_caller_os_error(void) {
#if ARCX_CKPT_TEST_WIN32
    SetLastError(ERROR_ACCESS_DENIED);
#else
    errno = EPERM;
#endif
}

/* ---- Deterministic clock fault-injection hook (internal tests only) ---- */
#if defined(ARCX_INTERNAL_TESTS)
static arcx_plat_sync_fault_op g_fault_target = ARCX_PLAT_FAULT_OP_COUNT;
static int g_fault_err_code = 0;
static uint32_t g_fault_hits = 0u;

static int clock_fault_cb(
    arcx_plat_sync_fault_op op,
    uint32_t call_ordinal,
    int *out_err
) {
    (void)call_ordinal;
    if (op == g_fault_target) {
        g_fault_hits += 1u;
        *out_err = g_fault_err_code;
        return 1;
    }
    return 0;
}

static void arm_clock_fault(arcx_plat_sync_fault_op op, int err_code) {
    g_fault_target = op;
    g_fault_err_code = err_code;
    g_fault_hits = 0u;
    arcx_plat_set_sync_fault_hook_for_test(clock_fault_cb);
}

static void clear_clock_fault(void) {
    g_fault_target = ARCX_PLAT_FAULT_OP_COUNT;
    g_fault_err_code = 0;
    g_fault_hits = 0u;
    arcx_plat_set_sync_fault_hook_for_test(NULL);
}
#endif

static void cleanup_hooks(void) {
    arcx_plat_set_monotonic_hook_for_test(NULL);
#if defined(ARCX_INTERNAL_TESTS)
    clear_clock_fault();
#endif
}

static arcx_context *create_ctx_with_elapsed(uint64_t max_elapsed_ms) {
    arcx_error *err = NULL;
    arcx_context_options opts;
    if (arcx_context_options_init(&opts, (uint32_t)sizeof(opts), &err) != ARCX_STATUS_OK ||
        err != NULL) {
        arcx_error_free(err);
        CHECK(0);
        return NULL;
    }
    opts.limits.max_elapsed_ms = max_elapsed_ms;
    arcx_context *ctx = arcx_context_create(&opts, &err);
    if (ctx == NULL || err != NULL) {
        arcx_error_free(err);
        CHECK(0);
        return NULL;
    }
    return ctx;
}

static void expect_ok(const arcx_context *ctx, uint64_t start_ns) {
    arcx_error *err = NULL;
    arcx_result_status st = arcx_context_check_checkpoint(ctx, start_ns, &err);
    CHECK(st == ARCX_STATUS_OK);
    CHECK(err == NULL);
    arcx_error_free(err);
}

static void expect_err(
    const arcx_context *ctx,
    uint64_t start_ns,
    arcx_result_status exp_status,
    arcx_error_category exp_cat,
    int32_t exp_code,
    arcx_os_error_domain exp_dom,
    int64_t exp_os_code
) {
    arcx_error *err = NULL;
    arcx_result_status st = arcx_context_check_checkpoint(ctx, start_ns, &err);
    CHECK(st == exp_status);
    CHECK(err != NULL);
    if (err != NULL) {
        CHECK(arcx_error_get_category(err) == exp_cat);
        CHECK(arcx_error_get_code(err) == exp_code);
        CHECK(arcx_error_get_os_domain(err) == exp_dom);
        CHECK(arcx_error_get_os_code(err) == exp_os_code);
    }
    arcx_error_free(err);
}

/*
 * Upper-layer CTX-C1 guard helper (uses strictly public API; never dereferences
 * opaque arcx_context). Demonstrates that when max_elapsed_ms > 0, callers must
 * fail closed if start_ns == 0 rather than silently bypassing deadline checking
 * via arcx_context_check_checkpoint(ctx, 0u, out_err).
 */
static arcx_result_status guarded_checkpoint_c1(
    const arcx_context *ctx,
    uint64_t start_ns,
    arcx_error **out_err
) {
    if (out_err != NULL) {
        *out_err = NULL;
    }
    if (ctx == NULL) {
        if (out_err != NULL) {
            *out_err = arcx_error_create(
                ARCX_ERR_INVALID_ARGUMENT,
                -1,
                ARCX_OS_ERR_DOMAIN_NONE,
                0,
                "ctx_c1_guard",
                "ctx",
                "NULL context pointer",
                ""
            );
        }
        return ARCX_STATUS_ERROR;
    }
    arcx_resource_limits lim;
    memset(&lim, 0, sizeof(lim));
    arcx_error *lim_err = NULL;
    if (arcx_resource_limits_init(&lim, (uint32_t)sizeof(lim), &lim_err) != ARCX_STATUS_OK) {
        if (out_err != NULL) {
            *out_err = lim_err;
        } else {
            arcx_error_free(lim_err);
        }
        return ARCX_STATUS_ERROR;
    }
    if (arcx_context_get_limits(ctx, &lim, &lim_err) != ARCX_STATUS_OK) {
        if (out_err != NULL) {
            *out_err = lim_err;
        } else {
            arcx_error_free(lim_err);
        }
        return ARCX_STATUS_ERROR;
    }
    if (lim.max_elapsed_ms > 0u && start_ns == 0u) {
        if (out_err != NULL) {
            *out_err = arcx_error_create(
                ARCX_ERR_INTERNAL,
                -13,
                ARCX_OS_ERR_DOMAIN_NONE,
                0,
                "ctx_c1_guard",
                "start_ns",
                "Missing start_ns with active monotonic deadline",
                ""
            );
        }
        return ARCX_STATUS_ERROR;
    }
    return arcx_context_check_checkpoint(ctx, start_ns, out_err);
}

static void test_t_ctx_01_cancelled_start_zero_and_nonzero(void) {
    arcx_context *ctx = create_ctx_with_elapsed(5000u);
    if (ctx == NULL) {
        return;
    }

    reset_clock_hook_state(UINT64_C(1000000000), 0, 0);
    arcx_plat_set_monotonic_hook_for_test(fake_clock_reader);
    arcx_context_request_cancel(ctx);

    expect_err(
        ctx,
        0u,
        ARCX_STATUS_CANCELLED,
        ARCX_ERR_CANCELLED,
        -11,
        ARCX_OS_ERR_DOMAIN_NONE,
        0
    );
    expect_err(
        ctx,
        UINT64_C(500000000),
        ARCX_STATUS_CANCELLED,
        ARCX_ERR_CANCELLED,
        -11,
        ARCX_OS_ERR_DOMAIN_NONE,
        0
    );
    CHECK(g_fake_clock_calls == 0u);

    cleanup_hooks();
    arcx_context_destroy(ctx);
}

static void test_t_ctx_02_to_05_deadline_boundaries(void) {
    const uint64_t start_ns = UINT64_C(1000000000000);
    const uint64_t limit_ns = UINT64_C(5000) * UINT64_C(1000000);
    arcx_context *ctx = create_ctx_with_elapsed(5000u);
    if (ctx == NULL) {
        return;
    }

    arcx_plat_set_monotonic_hook_for_test(fake_clock_reader);

    /* Stale *out_err pointer must be cleared on OK path */
    arcx_error *sentinel = arcx_error_create(
        ARCX_ERR_INTERNAL,
        -99,
        ARCX_OS_ERR_DOMAIN_NONE,
        0,
        "sentinel",
        "test",
        "stale error pointer",
        ""
    );
    CHECK(sentinel != NULL);
    if (sentinel != NULL) {
        reset_clock_hook_state(start_ns + UINT64_C(1000), 0, 0);
        arcx_error *err = sentinel;
        arcx_result_status st = arcx_context_check_checkpoint(ctx, start_ns, &err);
        CHECK(st == ARCX_STATUS_OK);
        CHECK(err == NULL);
        arcx_error_free(sentinel);
    }

    /* T-CTX-02: clean non-cancelled, non-expired sanity */
    reset_clock_hook_state(start_ns + UINT64_C(250000000), 0, 0);
    expect_ok(ctx, start_ns);
    CHECK(g_fake_clock_calls == 1u);

    /* T-CTX-03: elapsed = 4,999,999,999 ns (-1 ns before 5000 ms deadline) -> OK */
    reset_clock_hook_state(start_ns + limit_ns - UINT64_C(1), 0, 0);
    expect_ok(ctx, start_ns);

    /* T-CTX-04: exact 5,000,000,000 ns -> RESOURCE_LIMIT (-7) */
    reset_clock_hook_state(start_ns + limit_ns, 0, 0);
    expect_err(
        ctx,
        start_ns,
        ARCX_STATUS_ERROR,
        ARCX_ERR_RESOURCE_LIMIT,
        -7,
        ARCX_OS_ERR_DOMAIN_NONE,
        0
    );

    /* T-CTX-05: +1 ns (5,000,000,001 ns) and +60 s (65,000,000,000 ns) -> RESOURCE_LIMIT (-7) */
    reset_clock_hook_state(start_ns + limit_ns + UINT64_C(1), 0, 0);
    expect_err(
        ctx,
        start_ns,
        ARCX_STATUS_ERROR,
        ARCX_ERR_RESOURCE_LIMIT,
        -7,
        ARCX_OS_ERR_DOMAIN_NONE,
        0
    );
    reset_clock_hook_state(start_ns + UINT64_C(65000000000), 0, 0);
    expect_err(
        ctx,
        start_ns,
        ARCX_STATUS_ERROR,
        ARCX_ERR_RESOURCE_LIMIT,
        -7,
        ARCX_OS_ERR_DOMAIN_NONE,
        0
    );

    cleanup_hooks();
    arcx_context_destroy(ctx);
}

static void test_t_ctx_06_disabled_deadline_and_c1_guard(void) {
    arcx_context *ctx_timed = create_ctx_with_elapsed(5000u);
    arcx_context *ctx_untimed = create_ctx_with_elapsed(0u);
    if (ctx_timed == NULL || ctx_untimed == NULL) {
        arcx_context_destroy(ctx_timed);
        arcx_context_destroy(ctx_untimed);
        return;
    }

    arcx_plat_set_monotonic_hook_for_test(fake_clock_reader);

    /* Current API contract: start_ns == 0 with max_elapsed_ms == 5000 skips clock/deadline */
    reset_clock_hook_state(0u, 0, 0);
    expect_ok(ctx_timed, 0u);
    CHECK(g_fake_clock_calls == 0u);

    /* Current API contract: max_elapsed_ms == 0 with start_ns > 0 skips clock read */
    reset_clock_hook_state(0u, 0, 0);
    expect_ok(ctx_untimed, UINT64_C(123456789));
    CHECK(g_fake_clock_calls == 0u);

    /* Upper-layer CTX-C1 guard: max_elapsed_ms > 0 && start_ns == 0 fails closed */
    reset_clock_hook_state(0u, 0, 0);
    arcx_error *err = NULL;
    arcx_result_status st = guarded_checkpoint_c1(ctx_timed, 0u, &err);
    CHECK(st == ARCX_STATUS_ERROR);
    CHECK(err != NULL);
    if (err != NULL) {
        CHECK(arcx_error_get_category(err) == ARCX_ERR_INTERNAL);
        CHECK(arcx_error_get_code(err) == -13);
    }
    CHECK(g_fake_clock_calls == 0u);
    arcx_error_free(err);

    /* Simulated start_ns capture via public monotonic API feeding CTX-C1 guard */
    reset_clock_hook_state(0u, 0, 0);
    uint64_t bad_start = arcx_context_monotonic_now_ns();
    CHECK(bad_start == 0u);
    st = guarded_checkpoint_c1(ctx_timed, bad_start, &err);
    CHECK(st == ARCX_STATUS_ERROR);
    CHECK(err != NULL);
    if (err != NULL) {
        CHECK(arcx_error_get_category(err) == ARCX_ERR_INTERNAL);
    }
    arcx_error_free(err);

    /* CTX-C1 guard permits start_ns == 0 when max_elapsed_ms == 0 */
    reset_clock_hook_state(0u, 0, 0);
    st = guarded_checkpoint_c1(ctx_untimed, 0u, &err);
    CHECK(st == ARCX_STATUS_OK);
    CHECK(err == NULL);
    CHECK(g_fake_clock_calls == 0u);

    /* CTX-C1 guard delegates when max_elapsed_ms > 0 && start_ns > 0 */
    reset_clock_hook_state(UINT64_C(2000000000), 0, 0);
    st = guarded_checkpoint_c1(ctx_timed, UINT64_C(1000000000), &err);
    CHECK(st == ARCX_STATUS_OK);
    CHECK(err == NULL);
    CHECK(g_fake_clock_calls == 1u);

    cleanup_hooks();
    arcx_context_destroy(ctx_timed);
    arcx_context_destroy(ctx_untimed);
}

static void test_t_ctx_07_clock_failure_and_os_error_hygiene(void) {
    const uint64_t start_ns = UINT64_C(1000000000);
    arcx_context *ctx = create_ctx_with_elapsed(5000u);
    if (ctx == NULL) {
        return;
    }

    /* (a) Hook returning 0 without setting OS error: stale caller error MUST be cleared */
    arcx_plat_set_monotonic_hook_for_test(fake_clock_reader);
    reset_clock_hook_state(0u, 0, 0);
    dirty_caller_os_error();
    expect_err(
        ctx,
        start_ns,
        ARCX_STATUS_ERROR,
        ARCX_ERR_INTERNAL,
        -13,
        ARCX_OS_ERR_DOMAIN_NONE,
        0
    );

    /* (b) Hook returning 0 with explicit OS error: exact domain and code preserved */
#if ARCX_CKPT_TEST_WIN32
    reset_clock_hook_state(0u, 1, (int)ERROR_GEN_FAILURE);
    dirty_caller_os_error();
    expect_err(
        ctx,
        start_ns,
        ARCX_STATUS_ERROR,
        ARCX_ERR_INTERNAL,
        -13,
        ARCX_OS_ERR_DOMAIN_WIN32_ERROR,
        (int64_t)ERROR_GEN_FAILURE
    );
#else
    reset_clock_hook_state(0u, 1, ENOSYS);
    dirty_caller_os_error();
    expect_err(
        ctx,
        start_ns,
        ARCX_STATUS_ERROR,
        ARCX_ERR_INTERNAL,
        -13,
        ARCX_OS_ERR_DOMAIN_POSIX_ERRNO,
        (int64_t)ENOSYS
    );
#endif

    /* (c) Fault-injected native clock paths (ARCX_INTERNAL_TESTS only) */
#if defined(ARCX_INTERNAL_TESTS)
    arcx_plat_set_monotonic_hook_for_test(NULL);
#  if ARCX_CKPT_TEST_WIN32
    arm_clock_fault(ARCX_PLAT_FAULT_CLOCK_QPF, (int)ERROR_NOT_SUPPORTED);
    dirty_caller_os_error();
    expect_err(
        ctx,
        start_ns,
        ARCX_STATUS_ERROR,
        ARCX_ERR_INTERNAL,
        -13,
        ARCX_OS_ERR_DOMAIN_WIN32_ERROR,
        (int64_t)ERROR_NOT_SUPPORTED
    );
    CHECK(g_fault_hits == 1u);

    arm_clock_fault(ARCX_PLAT_FAULT_CLOCK_QPC, (int)ERROR_INVALID_FUNCTION);
    dirty_caller_os_error();
    expect_err(
        ctx,
        start_ns,
        ARCX_STATUS_ERROR,
        ARCX_ERR_INTERNAL,
        -13,
        ARCX_OS_ERR_DOMAIN_WIN32_ERROR,
        (int64_t)ERROR_INVALID_FUNCTION
    );
    CHECK(g_fault_hits == 1u);
#  else
    arm_clock_fault(ARCX_PLAT_FAULT_CLOCK_GETTIME, EIO);
    dirty_caller_os_error();
    expect_err(
        ctx,
        start_ns,
        ARCX_STATUS_ERROR,
        ARCX_ERR_INTERNAL,
        -13,
        ARCX_OS_ERR_DOMAIN_POSIX_ERRNO,
        (int64_t)EIO
    );
    CHECK(g_fault_hits == 1u);
#  endif
    clear_clock_fault();
#endif

    cleanup_hooks();
    arcx_context_destroy(ctx);
}

static void test_t_ctx_08_clock_anomalies(void) {
    arcx_context *ctx = create_ctx_with_elapsed(5000u);
    if (ctx == NULL) {
        return;
    }

    arcx_plat_set_monotonic_hook_for_test(fake_clock_reader);

    /* now_ns == 1u: start_ns == 10u -> INTERNAL (-14); start_ns == 1u -> OK */
    reset_clock_hook_state(1u, 0, 0);
    expect_err(
        ctx,
        10u,
        ARCX_STATUS_ERROR,
        ARCX_ERR_INTERNAL,
        -14,
        ARCX_OS_ERR_DOMAIN_NONE,
        0
    );
    expect_ok(ctx, 1u);

    /* now_ns == UINT64_MAX: start_ns == UINT64_MAX - 1000 -> OK; start_ns == 1u -> RESOURCE_LIMIT (-7) */
    reset_clock_hook_state(UINT64_MAX, 0, 0);
    expect_ok(ctx, UINT64_MAX - UINT64_C(1000));
    expect_err(
        ctx,
        1u,
        ARCX_STATUS_ERROR,
        ARCX_ERR_RESOURCE_LIMIT,
        -7,
        ARCX_OS_ERR_DOMAIN_NONE,
        0
    );

    /* now_ns == start_ns - 1 -> INTERNAL (-14) */
    const uint64_t start_ns = UINT64_C(50000000000);
    reset_clock_hook_state(start_ns - UINT64_C(1), 0, 0);
    expect_err(
        ctx,
        start_ns,
        ARCX_STATUS_ERROR,
        ARCX_ERR_INTERNAL,
        -14,
        ARCX_OS_ERR_DOMAIN_NONE,
        0
    );

    cleanup_hooks();
    arcx_context_destroy(ctx);
}

static void test_t_ctx_09_extreme_max_elapsed_ms(void) {
    /* max_elapsed_ms = 1u: 999,999 ns -> OK, 1,000,000 ns -> RESOURCE_LIMIT (-7) */
    arcx_context *ctx_1ms = create_ctx_with_elapsed(1u);
    arcx_context *ctx_max = create_ctx_with_elapsed(UINT64_MAX);
    if (ctx_1ms == NULL || ctx_max == NULL) {
        arcx_context_destroy(ctx_1ms);
        arcx_context_destroy(ctx_max);
        return;
    }

    arcx_plat_set_monotonic_hook_for_test(fake_clock_reader);

    const uint64_t start_ns = UINT64_C(1000000000);
    reset_clock_hook_state(start_ns + UINT64_C(999999), 0, 0);
    expect_ok(ctx_1ms, start_ns);

    reset_clock_hook_state(start_ns + UINT64_C(1000000), 0, 0);
    expect_err(
        ctx_1ms,
        start_ns,
        ARCX_STATUS_ERROR,
        ARCX_ERR_RESOURCE_LIMIT,
        -7,
        ARCX_OS_ERR_DOMAIN_NONE,
        0
    );

    /* max_elapsed_ms = UINT64_MAX: start_ns = 1u, now_ns = UINT64_MAX -> OK, no overflow */
    reset_clock_hook_state(UINT64_MAX, 0, 0);
    expect_ok(ctx_max, 1u);

    cleanup_hooks();
    arcx_context_destroy(ctx_1ms);
    arcx_context_destroy(ctx_max);
}

static void test_t_ctx_10_cancel_precedence(void) {
    const uint64_t start_ns = UINT64_C(100000000000);
    arcx_context *ctx = create_ctx_with_elapsed(5000u);
    if (ctx == NULL) {
        return;
    }

    arcx_plat_set_monotonic_hook_for_test(fake_clock_reader);
    arcx_context_request_cancel(ctx);

    /* (a) Expired deadline + cancel -> CANCELLED (-11) */
    reset_clock_hook_state(start_ns + UINT64_C(60000000000), 0, 0);
    expect_err(
        ctx,
        start_ns,
        ARCX_STATUS_CANCELLED,
        ARCX_ERR_CANCELLED,
        -11,
        ARCX_OS_ERR_DOMAIN_NONE,
        0
    );
    CHECK(g_fake_clock_calls == 0u);

    /* (b) Clock failure (now_ns == 0) + cancel -> CANCELLED (-11) */
#if ARCX_CKPT_TEST_WIN32
    const int clock_err_val = (int)ERROR_GEN_FAILURE;
#else
    const int clock_err_val = EIO;
#endif
    reset_clock_hook_state(0u, 1, clock_err_val);
    expect_err(
        ctx,
        start_ns,
        ARCX_STATUS_CANCELLED,
        ARCX_ERR_CANCELLED,
        -11,
        ARCX_OS_ERR_DOMAIN_NONE,
        0
    );
    CHECK(g_fake_clock_calls == 0u);

    /* (c) Clock regression (now_ns < start_ns) + cancel -> CANCELLED (-11) */
    reset_clock_hook_state(start_ns - UINT64_C(1), 0, 0);
    expect_err(
        ctx,
        start_ns,
        ARCX_STATUS_CANCELLED,
        ARCX_ERR_CANCELLED,
        -11,
        ARCX_OS_ERR_DOMAIN_NONE,
        0
    );
    CHECK(g_fake_clock_calls == 0u);

    cleanup_hooks();
    arcx_context_destroy(ctx);
}

static void test_t_ctx_11_single_thread_post_reset(void) {
    const uint64_t start_ns = UINT64_C(1000000000);
    arcx_context *ctx = create_ctx_with_elapsed(5000u);
    if (ctx == NULL) {
        return;
    }

    arcx_plat_set_monotonic_hook_for_test(fake_clock_reader);
    reset_clock_hook_state(start_ns + UINT64_C(1000000), 0, 0);

    arcx_context_request_cancel(ctx);
    CHECK(arcx_context_is_cancelled(ctx) == 1);
    expect_err(
        ctx,
        start_ns,
        ARCX_STATUS_CANCELLED,
        ARCX_ERR_CANCELLED,
        -11,
        ARCX_OS_ERR_DOMAIN_NONE,
        0
    );

    arcx_error *err = NULL;
    CHECK(arcx_context_reset_cancel(ctx, &err) == ARCX_STATUS_OK);
    CHECK(err == NULL);
    arcx_error_free(err);
    CHECK(arcx_context_is_cancelled(ctx) == 0);
    expect_ok(ctx, start_ns);

    arcx_context_request_cancel(ctx);
    CHECK(arcx_context_is_cancelled(ctx) == 1);
    expect_err(
        ctx,
        start_ns,
        ARCX_STATUS_CANCELLED,
        ARCX_ERR_CANCELLED,
        -11,
        ARCX_OS_ERR_DOMAIN_NONE,
        0
    );

    cleanup_hooks();
    arcx_context_destroy(ctx);
}

int main(void) {
    arcx_error *err = NULL;
    if (arcx_global_init(&err) != ARCX_STATUS_OK || err != NULL) {
        fprintf(stderr, "FAIL: arcx_global_init failed\n");
        arcx_error_free(err);
        return 1;
    }

    test_t_ctx_01_cancelled_start_zero_and_nonzero();
    test_t_ctx_02_to_05_deadline_boundaries();
    test_t_ctx_06_disabled_deadline_and_c1_guard();
    test_t_ctx_07_clock_failure_and_os_error_hygiene();
    test_t_ctx_08_clock_anomalies();
    test_t_ctx_09_extreme_max_elapsed_ms();
    test_t_ctx_10_cancel_precedence();
    test_t_ctx_11_single_thread_post_reset();

    cleanup_hooks();

    if (g_failures != 0) {
        fprintf(stderr, "[P1-03-02 ContextCheckpoint] FAIL (%d checks failed)\n", g_failures);
        return 1;
    }

    printf("[P1-03-02 ContextCheckpoint] PASS (T-CTX-01..11)\n");
    return 0;
}
