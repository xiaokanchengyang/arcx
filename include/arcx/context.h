#ifndef ARCX_CONTEXT_H
#define ARCX_CONTEXT_H

/*
 * ARCX P1-02A Core Context & Cancellation Header (UNFROZEN).
 *
 * Concurrency & Ownership Contract (DECIDED / 0.1 Baseline):
 * 1. Caller owns `arcx_context *` via `arcx_context_create()` / `arcx_context_destroy()`.
 *    Never pass `arcx_context *` directly to C stdlib `free()`.
 * 2. Each `arcx_context *` MUST be used sequentially by at most one thread at a time.
 * 3. Callbacks (e.g. `log_cb`) MUST NOT re-enter any API on the same `arcx_context *`.
 * 4. ONLY `arcx_context_request_cancel(ctx)` may be invoked from another thread, and ONLY
 *    while `ctx` is guaranteed alive.
 * 5. Caller MUST stop and synchronize (e.g. thread join) all external threads that might call
 *    `arcx_context_request_cancel(ctx)` BEFORE calling `arcx_context_destroy(ctx)`.
 *    Concurrent execution of `arcx_context_destroy()` and `arcx_context_request_cancel()`
 *    on the same pointer is UNDEFINED BEHAVIOR.
 * 6. `arcx_context_request_cancel()` is NOT async-signal-safe (do NOT call from POSIX signal handlers).
 * 7. Multi-context concurrent ZIP header operations remain UNSUPPORTED in 0.1 (`OPEN-02`).
 */

#include "arcx/error.h"
#include "arcx/types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct arcx_context arcx_context;

typedef void (ARCX_CALL *arcx_log_fn)(
    int32_t level,
    const char *stage,
    const char *message,
    void *user_data
);

/*
 * Context creation options (UNFROZEN).
 * - Caller MUST set `struct_size = sizeof(arcx_context_options)` and
 *   `version = ARCX_API_DRAFT_VERSION` (or call `arcx_context_options_init()`).
 * - `flags` has no defined bits in 0.1 P1-02A and MUST be `0u`.
 * - `reserved0` is reserved for future expansion and MUST be `0u`.
 *   Non-zero `flags` or `reserved0` is rejected with ARCX_ERR_INVALID_ARGUMENT.
 */
typedef struct arcx_context_options {
    uint32_t struct_size;
    uint32_t version;
    uint32_t flags;
    uint32_t reserved0;
    arcx_resource_limits limits;
    arcx_log_fn log_cb;
    void *log_user_data;
} arcx_context_options;

/*
 * Minimal idempotent one-time library initialization (0.1 P1-02A: platform init only;
 * performs NO Backend registration, NO libarchive calls, NO network I/O).
 * Repeated calls return ARCX_STATUS_OK once initialized; if a prior attempt failed,
 * subsequent calls cleanly re-attempt initialization rather than latching stale success.
 */
ARCX_API arcx_result_status ARCX_CALL arcx_global_init(arcx_error **out_err);

/* Initializes `limits` with defensive non-zero resource defaults (RESOURCE_AND_CONCURRENCY.md). */
ARCX_API arcx_result_status ARCX_CALL arcx_resource_limits_init(
    arcx_resource_limits *limits,
    uint32_t struct_size,
    arcx_error **out_err
);

/* Initializes `opts` with `struct_size`, `version`, and defensive default resource limits. */
ARCX_API arcx_result_status ARCX_CALL arcx_context_options_init(
    arcx_context_options *opts,
    uint32_t struct_size,
    arcx_error **out_err
);

/*
 * Creates a caller-owned `arcx_context *`.
 * - `opts == NULL`: initializes using safe defensive default options.
 * - `opts != NULL`: strictly validates `opts->struct_size`, `opts->version`, and `opts->limits`.
 * Returns NULL on invalid options or OOM (`*out_err` populated unless `out_err == NULL` or OOM).
 */
ARCX_API arcx_context * ARCX_CALL arcx_context_create(
    const arcx_context_options *opts,
    arcx_error **out_err
);

/* Destroys `ctx` (NULL-safe). All external cancel callers must already be joined/stopped. */
ARCX_API void ARCX_CALL arcx_context_destroy(arcx_context *ctx);

/*
 * Copies effective normalized limits configured on `ctx` into `out_limits`.
 * Caller MUST initialize `out_limits->struct_size = (uint32_t)sizeof(arcx_resource_limits)`
 * and `out_limits->version` to `0u` or `ARCX_API_DRAFT_VERSION` (e.g. via
 * `arcx_resource_limits_init()` or zero-init + setting `struct_size`) BEFORE calling.
 * Mismatched `struct_size` or unsupported `version` fails with ARCX_ERR_INVALID_ARGUMENT
 * without writing any bytes to `out_limits`.
 */
ARCX_API arcx_result_status ARCX_CALL arcx_context_get_limits(
    const arcx_context *ctx,
    arcx_resource_limits *out_limits,
    arcx_error **out_err
);

/*
 * Requests cooperative cancellation on a live `ctx` using atomic release visibility semantics.
 * Idempotent (repeated calls safely keep cancellation latched). NULL-safe.
 * Cross-thread safe ONLY while `ctx` is live before `arcx_context_destroy(ctx)` begins.
 * NOT async-signal-safe; does NOT forcibly terminate threads.
 */
ARCX_API void ARCX_CALL arcx_context_request_cancel(arcx_context *ctx);

/* Checkpoint read using atomic acquire semantics (returns 1 if cancelled, 0 otherwise). */
ARCX_API int32_t ARCX_CALL arcx_context_is_cancelled(const arcx_context *ctx);

/*
 * Clears the cancellation flag on `ctx` between sequential operations.
 * Must only be called by the owning thread when no external cancel thread is active.
 */
ARCX_API arcx_result_status ARCX_CALL arcx_context_reset_cancel(
    arcx_context *ctx,
    arcx_error **out_err
);

/*
 * Worker-thread cooperative cancellation & monotonic deadline checkpoint:
 * - Reads cancel flag first (`acquire`): returns ARCX_STATUS_CANCELLED (`ARCX_ERR_CANCELLED`).
 * - If `start_ns > 0` and `ctx->limits.max_elapsed_ms > 0`, reads OS monotonic clock:
 *   - If clock reading fails (`now_ns == 0`), fails closed returning ARCX_STATUS_ERROR
 *     with `ARCX_ERR_INTERNAL` (never treats failure as 0 elapsed time).
 *   - If `now_ns < start_ns` (clock anomaly or future start_ns), fails closed returning
 *     ARCX_STATUS_ERROR with `ARCX_ERR_INTERNAL` (never treats elapsed as 0).
 *   - If `(now_ns - start_ns) / 1000000 >= max_elapsed_ms`, returns ARCX_STATUS_ERROR
 *     with `ARCX_ERR_RESOURCE_LIMIT`.
 * - Otherwise returns ARCX_STATUS_OK (`*out_err == NULL`).
 */
ARCX_API arcx_result_status ARCX_CALL arcx_context_check_checkpoint(
    const arcx_context *ctx,
    uint64_t start_ns,
    arcx_error **out_err
);

/*
 * Reads OS monotonic clock in nanoseconds.
 * Returns a strictly non-zero timestamp (> 0) on success, or `0` if the platform
 * monotonic clock is unavailable, invalid, or overflows uint64 nanoseconds.
 * Callers must treat `0` as clock-read failure.
 */
ARCX_API uint64_t ARCX_CALL arcx_context_monotonic_now_ns(void);

#ifdef __cplusplus
}
#endif

#endif /* ARCX_CONTEXT_H */
