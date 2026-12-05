#include "arcx/arcx.h"
#include "platform/platform.h"

#include <stdio.h>

static uint64_t g_fake_clock_ns = 0u;

static uint64_t fake_clock_reader(void) {
    return g_fake_clock_ns;
}

int main(void) {
    arcx_error *err = NULL;

    /* 1. Simulate monotonic clock unavailable during bootstrap -> global_init must fail */
    g_fake_clock_ns = 0u;
    arcx_plat_set_monotonic_hook_for_test(fake_clock_reader);
    if (arcx_global_init(&err) != ARCX_STATUS_ERROR ||
        err == NULL || arcx_error_get_category(err) != ARCX_ERR_INTERNAL) {
        fprintf(stderr, "FAIL: arcx_global_init did not fail when monotonic clock returned 0\n");
        arcx_plat_set_monotonic_hook_for_test(NULL);
        arcx_error_free(err);
        return 1;
    }
    arcx_error_free(err);

    /* 2. Restore real OS monotonic clock -> global_init retries cleanly and succeeds */
    arcx_plat_set_monotonic_hook_for_test(NULL);
    if (arcx_global_init(&err) != ARCX_STATUS_OK || err != NULL) {
        fprintf(stderr, "FAIL: arcx_global_init did not recover after clock became available\n");
        arcx_error_free(err);
        return 1;
    }

    /* 3. Context with deadline monitoring enabled */
    arcx_context_options opts;
    if (arcx_context_options_init(&opts, (uint32_t)sizeof(opts), &err) != ARCX_STATUS_OK || err != NULL) {
        fprintf(stderr, "FAIL: options_init failed\n");
        arcx_error_free(err);
        return 1;
    }
    opts.limits.max_elapsed_ms = 5000u;
    arcx_context *ctx = arcx_context_create(&opts, &err);
    if (ctx == NULL || err != NULL) {
        fprintf(stderr, "FAIL: context_create failed\n");
        arcx_error_free(err);
        return 1;
    }

    const uint64_t start_ns = UINT64_C(1000000000000);
    g_fake_clock_ns = start_ns + UINT64_C(100000000); /* +100ms < 5000ms */
    arcx_plat_set_monotonic_hook_for_test(fake_clock_reader);
    if (arcx_context_check_checkpoint(ctx, start_ns, &err) != ARCX_STATUS_OK || err != NULL) {
        fprintf(stderr, "FAIL: valid within-budget checkpoint failed\n");
        arcx_plat_set_monotonic_hook_for_test(NULL);
        arcx_error_free(err);
        arcx_context_destroy(ctx);
        return 1;
    }

    /* 4. Simulate clock read failure (now_ns == 0) during checkpoint -> MUST fail closed */
    g_fake_clock_ns = 0u;
    if (arcx_context_check_checkpoint(ctx, start_ns, &err) != ARCX_STATUS_ERROR ||
        err == NULL || arcx_error_get_category(err) != ARCX_ERR_INTERNAL) {
        fprintf(stderr, "FAIL: now_ns == 0 must fail closed with ARCX_ERR_INTERNAL\n");
        arcx_plat_set_monotonic_hook_for_test(NULL);
        arcx_error_free(err);
        arcx_context_destroy(ctx);
        return 1;
    }
    arcx_error_free(err);

    /* 5. Simulate clock regression / invalid future start_ns (now_ns < start_ns) -> MUST fail closed */
    g_fake_clock_ns = start_ns - UINT64_C(1);
    if (arcx_context_check_checkpoint(ctx, start_ns, &err) != ARCX_STATUS_ERROR ||
        err == NULL || arcx_error_get_category(err) != ARCX_ERR_INTERNAL) {
        fprintf(stderr, "FAIL: now_ns < start_ns must fail closed with ARCX_ERR_INTERNAL\n");
        arcx_plat_set_monotonic_hook_for_test(NULL);
        arcx_error_free(err);
        arcx_context_destroy(ctx);
        return 1;
    }
    arcx_error_free(err);

    /* 6. Simulate exact deadline threshold reached -> ARCX_ERR_RESOURCE_LIMIT */
    g_fake_clock_ns = start_ns + UINT64_C(5000) * UINT64_C(1000000);
    if (arcx_context_check_checkpoint(ctx, start_ns, &err) != ARCX_STATUS_ERROR ||
        err == NULL || arcx_error_get_category(err) != ARCX_ERR_RESOURCE_LIMIT) {
        fprintf(stderr, "FAIL: exact deadline threshold did not trigger ARCX_ERR_RESOURCE_LIMIT\n");
        arcx_plat_set_monotonic_hook_for_test(NULL);
        arcx_error_free(err);
        arcx_context_destroy(ctx);
        return 1;
    }
    arcx_error_free(err);

    arcx_plat_set_monotonic_hook_for_test(NULL);
    arcx_context_destroy(ctx);
    printf("[P1-02A ClockFault] PASS\n");
    return 0;
}
