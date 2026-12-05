#include "arcx/arcx.h"

#include <stdio.h>
#include <string.h>

int main(void) {
    arcx_error *err = NULL;

    /* 1. Idempotent global init */
    if (arcx_global_init(&err) != ARCX_STATUS_OK || err != NULL ||
        arcx_global_init(&err) != ARCX_STATUS_OK || err != NULL) {
        fprintf(stderr, "FAIL: arcx_global_init idempotency check failed\n");
        arcx_error_free(err);
        return 1;
    }

    /* 2. Default NULL config context */
    arcx_context *ctx_default = arcx_context_create(NULL, &err);
    if (ctx_default == NULL || err != NULL) {
        fprintf(stderr, "FAIL: arcx_context_create(NULL) failed\n");
        arcx_error_free(err);
        return 1;
    }
    arcx_resource_limits lim;
    memset(&lim, 0, sizeof(lim));
    /* Uninitialized out_limits.struct_size == 0 must be rejected without writing */
    lim.max_entries = UINT64_C(42);
    if (arcx_context_get_limits(ctx_default, &lim, &err) != ARCX_STATUS_ERROR ||
        err == NULL || arcx_error_get_category(err) != ARCX_ERR_INVALID_ARGUMENT ||
        lim.max_entries != UINT64_C(42)) {
        fprintf(stderr, "FAIL: get_limits allowed zero struct_size or overwrote output\n");
        arcx_error_free(err);
        arcx_context_destroy(ctx_default);
        return 1;
    }
    arcx_error_free(err);

    memset(&lim, 0, sizeof(lim));
    lim.struct_size = (uint32_t)sizeof(lim);
    lim.version = 777u;
    lim.max_entries = UINT64_C(99);
    if (arcx_context_get_limits(ctx_default, &lim, &err) != ARCX_STATUS_ERROR ||
        err == NULL || arcx_error_get_category(err) != ARCX_ERR_INVALID_ARGUMENT ||
        lim.max_entries != UINT64_C(99)) {
        fprintf(stderr, "FAIL: get_limits allowed invalid version or overwrote output\n");
        arcx_error_free(err);
        arcx_context_destroy(ctx_default);
        return 1;
    }
    arcx_error_free(err);

    memset(&lim, 0, sizeof(lim));
    lim.struct_size = (uint32_t)sizeof(lim);
    if (arcx_context_get_limits(ctx_default, &lim, &err) != ARCX_STATUS_OK ||
        err != NULL || lim.max_threads != 1u || lim.max_entries == 0u ||
        lim.version != ARCX_API_DRAFT_VERSION) {
        fprintf(stderr, "FAIL: default context limits invalid\n");
        arcx_error_free(err);
        arcx_context_destroy(ctx_default);
        return 1;
    }
    arcx_context_destroy(ctx_default);
    arcx_context_destroy(NULL);

    /* 3. Struct size & version boundary rejections */
    arcx_context_options bad_opts;
    memset(&bad_opts, 0, sizeof(bad_opts));
    bad_opts.struct_size = 4u;
    bad_opts.version = ARCX_API_DRAFT_VERSION;
    if (arcx_context_create(&bad_opts, &err) != NULL ||
        err == NULL || arcx_error_get_category(err) != ARCX_ERR_INVALID_ARGUMENT) {
        fprintf(stderr, "FAIL: bad opts.struct_size did not return INVALID_ARGUMENT\n");
        arcx_error_free(err);
        return 1;
    }
    arcx_error_free(err);

    arcx_context_options_init(&bad_opts, (uint32_t)sizeof(bad_opts), &err);
    bad_opts.version = 999u;
    if (arcx_context_create(&bad_opts, &err) != NULL ||
        err == NULL || arcx_error_get_category(err) != ARCX_ERR_INVALID_ARGUMENT) {
        fprintf(stderr, "FAIL: bad opts.version did not return INVALID_ARGUMENT\n");
        arcx_error_free(err);
        return 1;
    }
    arcx_error_free(err);

    /* Reject uninitialized/unsupported flags and non-zero reserved0 */
    arcx_context_options_init(&bad_opts, (uint32_t)sizeof(bad_opts), &err);
    bad_opts.flags = 1u;
    if (arcx_context_create(&bad_opts, &err) != NULL ||
        err == NULL || arcx_error_get_category(err) != ARCX_ERR_INVALID_ARGUMENT) {
        fprintf(stderr, "FAIL: non-zero opts.flags was not rejected\n");
        arcx_error_free(err);
        return 1;
    }
    arcx_error_free(err);

    arcx_context_options_init(&bad_opts, (uint32_t)sizeof(bad_opts), &err);
    bad_opts.reserved0 = 1u;
    if (arcx_context_create(&bad_opts, &err) != NULL ||
        err == NULL || arcx_error_get_category(err) != ARCX_ERR_INVALID_ARGUMENT) {
        fprintf(stderr, "FAIL: non-zero opts.reserved0 was not rejected\n");
        arcx_error_free(err);
        return 1;
    }
    arcx_error_free(err);

    /* Explicit max_threads == 0 selects 0.1 single-thread default (normalized to 1) */
    arcx_context_options zero_threads_opts;
    arcx_context_options_init(&zero_threads_opts, (uint32_t)sizeof(zero_threads_opts), &err);
    zero_threads_opts.limits.max_threads = 0u;
    arcx_context *ctx_norm = arcx_context_create(&zero_threads_opts, &err);
    if (ctx_norm == NULL || err != NULL) {
        fprintf(stderr, "FAIL: max_threads == 0 should normalize cleanly\n");
        arcx_error_free(err);
        return 1;
    }
    arcx_resource_limits norm_lim;
    arcx_resource_limits_init(&norm_lim, (uint32_t)sizeof(norm_lim), &err);
    if (arcx_context_get_limits(ctx_norm, &norm_lim, &err) != ARCX_STATUS_OK ||
        err != NULL || norm_lim.max_threads != 1u) {
        fprintf(stderr, "FAIL: max_threads == 0 did not normalize to 1\n");
        arcx_error_free(err);
        arcx_context_destroy(ctx_norm);
        return 1;
    }
    arcx_context_destroy(ctx_norm);

    /* Reject max_threads > 1 in 0.1 single-thread skeleton */
    arcx_context_options_init(&bad_opts, (uint32_t)sizeof(bad_opts), &err);
    bad_opts.limits.max_threads = 4u;
    if (arcx_context_create(&bad_opts, &err) != NULL ||
        err == NULL || arcx_error_get_category(err) != ARCX_ERR_INVALID_ARGUMENT) {
        fprintf(stderr, "FAIL: 0.1 must reject limits.max_threads > 1\n");
        arcx_error_free(err);
        return 1;
    }
    arcx_error_free(err);

    /* Reject stray limit fields when nested limits struct_size/version were left zeroed */
    memset(&bad_opts, 0, sizeof(bad_opts));
    bad_opts.struct_size = (uint32_t)sizeof(bad_opts);
    bad_opts.version = ARCX_API_DRAFT_VERSION;
    bad_opts.limits.max_entries = 10u;
    if (arcx_context_create(&bad_opts, &err) != NULL ||
        err == NULL || arcx_error_get_category(err) != ARCX_ERR_INVALID_ARGUMENT) {
        fprintf(stderr, "FAIL: uninitialized nested limits header was not rejected\n");
        arcx_error_free(err);
        return 1;
    }
    arcx_error_free(err);

    /* 4. NULL argument guards */
    if (arcx_context_get_limits(NULL, &lim, &err) != ARCX_STATUS_ERROR || err == NULL) {
        fprintf(stderr, "FAIL: get_limits(NULL) guard failed\n");
        arcx_error_free(err);
        return 1;
    }
    arcx_error_free(err);
    if (arcx_context_reset_cancel(NULL, &err) != ARCX_STATUS_ERROR || err == NULL) {
        fprintf(stderr, "FAIL: reset_cancel(NULL) guard failed\n");
        arcx_error_free(err);
        return 1;
    }
    arcx_error_free(err);
    if (arcx_context_check_checkpoint(NULL, 0u, &err) != ARCX_STATUS_ERROR || err == NULL) {
        fprintf(stderr, "FAIL: check_checkpoint(NULL) guard failed\n");
        arcx_error_free(err);
        return 1;
    }
    arcx_error_free(err);

    /* 5. Single-thread cancel before, after, repeated, reset, and monotonic deadline */
    arcx_context_options opts;
    if (arcx_context_options_init(&opts, (uint32_t)sizeof(opts), &err) != ARCX_STATUS_OK ||
        err != NULL) {
        fprintf(stderr, "FAIL: options_init failed\n");
        return 1;
    }
    opts.limits.max_elapsed_ms = 5000u;
    arcx_context *ctx = arcx_context_create(&opts, &err);
    if (ctx == NULL || err != NULL) {
        fprintf(stderr, "FAIL: valid context_create failed\n");
        arcx_error_free(err);
        return 1;
    }

    uint64_t t0 = arcx_context_monotonic_now_ns();
    if (t0 == 0u) {
        fprintf(stderr, "FAIL: monotonic clock returned 0\n");
        arcx_context_destroy(ctx);
        return 1;
    }

    if (arcx_context_is_cancelled(ctx) != 0 ||
        arcx_context_check_checkpoint(ctx, t0, &err) != ARCX_STATUS_OK ||
        err != NULL) {
        fprintf(stderr, "FAIL: initial uncancelled state mismatch\n");
        arcx_error_free(err);
        arcx_context_destroy(ctx);
        return 1;
    }

    arcx_context_request_cancel(NULL);
    arcx_context_request_cancel(ctx);
    arcx_context_request_cancel(ctx); /* repeated idempotent */

    if (arcx_context_is_cancelled(ctx) != 1 ||
        arcx_context_check_checkpoint(ctx, t0, &err) != ARCX_STATUS_CANCELLED ||
        err == NULL || arcx_error_get_category(err) != ARCX_ERR_CANCELLED) {
        fprintf(stderr, "FAIL: cancelled state / checkpoint mismatch\n");
        arcx_error_free(err);
        arcx_context_destroy(ctx);
        return 1;
    }
    arcx_error_free(err);

    if (arcx_context_reset_cancel(ctx, &err) != ARCX_STATUS_OK ||
        err != NULL || arcx_context_is_cancelled(ctx) != 0) {
        fprintf(stderr, "FAIL: reset_cancel failed\n");
        arcx_error_free(err);
        arcx_context_destroy(ctx);
        return 1;
    }

    /* Future start_ns (now_ns < start_ns) must fail closed, never return OK as 0 elapsed */
    uint64_t future_start = UINT64_MAX - UINT64_C(1000);
    if (arcx_context_check_checkpoint(ctx, future_start, &err) != ARCX_STATUS_ERROR ||
        err == NULL || arcx_error_get_category(err) != ARCX_ERR_INTERNAL) {
        fprintf(stderr, "FAIL: now_ns < start_ns guard did not fail closed\n");
        arcx_error_free(err);
        arcx_context_destroy(ctx);
        return 1;
    }
    arcx_error_free(err);

    /* Expired monotonic deadline test (start_ns sufficiently in the past) */
    uint64_t expired_start = (t0 > UINT64_C(6000000000)) ? (t0 - UINT64_C(6000000000)) : 1u;
    if (t0 > UINT64_C(6000000000)) {
        if (arcx_context_check_checkpoint(ctx, expired_start, &err) != ARCX_STATUS_ERROR ||
            err == NULL || arcx_error_get_category(err) != ARCX_ERR_RESOURCE_LIMIT) {
            fprintf(stderr, "FAIL: expired deadline checkpoint failed\n");
            arcx_error_free(err);
            arcx_context_destroy(ctx);
            return 1;
        }
        arcx_error_free(err);
    }

    arcx_context_destroy(ctx);
    printf("[P1-02A ContextCancel] PASS\n");
    return 0;
}
