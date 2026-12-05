#include "arcx/context.h"
#include "core/error_internal.h"
#include "platform/platform.h"

#include <stdlib.h>
#include <string.h>

struct arcx_context {
    arcx_plat_atomic_flag cancel_flag;
    uint32_t flags;
    uint32_t reserved0;
    arcx_resource_limits limits;
    arcx_log_fn log_cb;
    void *log_user_data;
};

static int arcx_core_bootstrap_once(void) {
    /*
     * 0.1 P1-02A minimal platform check only.
     * Deliberately performs ZERO libarchive calls and ZERO Backend Manager registration.
     */
    (void)arcx_plat_monotonic_now_ns();
    return 0;
}

static void arcx_fill_default_limits(arcx_resource_limits *limits) {
    memset(limits, 0, sizeof(*limits));
    limits->struct_size = (uint32_t)sizeof(*limits);
    limits->version = ARCX_API_DRAFT_VERSION;
    limits->max_entries = UINT64_C(1000000);
    limits->max_file_size_bytes = UINT64_C(4) * UINT64_C(1024) * UINT64_C(1024) * UINT64_C(1024);
    limits->max_total_size_bytes = UINT64_C(16) * UINT64_C(1024) * UINT64_C(1024) * UINT64_C(1024);
    limits->max_sparse_logical_bytes = UINT64_C(16) * UINT64_C(1024) * UINT64_C(1024) * UINT64_C(1024);
    limits->max_metadata_bytes = UINT64_C(16) * UINT64_C(1024) * UINT64_C(1024);
    limits->max_codec_memory_bytes = UINT64_C(512) * UINT64_C(1024) * UINT64_C(1024);
    limits->max_output_buffer_bytes = UINT64_C(64) * UINT64_C(1024) * UINT64_C(1024);
    limits->max_path_length = 4096u;
    limits->max_directory_depth = 128u;
    limits->max_compression_ratio = 0u;
    limits->max_threads = 1u;
    limits->max_elapsed_ms = 0u;
}

static int arcx_validate_limits_struct(const arcx_resource_limits *limits, arcx_error **out_err) {
    if (limits->struct_size != (uint32_t)sizeof(*limits)) {
        arcx_error_set(
            out_err,
            ARCX_ERR_INVALID_ARGUMENT,
            -2,
            ARCX_OS_ERR_DOMAIN_NONE,
            0,
            "context_create",
            "limits.struct_size",
            "Invalid arcx_resource_limits struct_size",
            ""
        );
        return -1;
    }
    if (limits->version != ARCX_API_DRAFT_VERSION) {
        arcx_error_set(
            out_err,
            ARCX_ERR_INVALID_ARGUMENT,
            -3,
            ARCX_OS_ERR_DOMAIN_NONE,
            0,
            "context_create",
            "limits.version",
            "Unsupported arcx_resource_limits version",
            ""
        );
        return -1;
    }
    if (limits->max_threads > 1u) {
        arcx_error_set(
            out_err,
            ARCX_ERR_INVALID_ARGUMENT,
            -4,
            ARCX_OS_ERR_DOMAIN_NONE,
            0,
            "context_create",
            "limits.max_threads",
            "0.1 Core Skeleton supports only single-thread context execution (max_threads <= 1)",
            ""
        );
        return -1;
    }
    return 0;
}

arcx_result_status ARCX_CALL arcx_global_init(arcx_error **out_err) {
    if (out_err != NULL) {
        *out_err = NULL;
    }
    if (arcx_plat_global_init_once(arcx_core_bootstrap_once) != 0) {
        arcx_os_error_domain dom = ARCX_OS_ERR_DOMAIN_NONE;
        int64_t code = 0;
        arcx_plat_capture_os_error(&dom, &code);
        arcx_error_set(
            out_err,
            ARCX_ERR_INTERNAL,
            -10,
            dom,
            code,
            "global_init",
            "platform_init_once",
            "Global one-time platform initialization failed",
            ""
        );
        return ARCX_STATUS_ERROR;
    }
    return ARCX_STATUS_OK;
}

arcx_result_status ARCX_CALL arcx_resource_limits_init(
    arcx_resource_limits *limits,
    uint32_t struct_size,
    arcx_error **out_err
) {
    if (out_err != NULL) {
        *out_err = NULL;
    }
    if (limits == NULL) {
        arcx_error_set(
            out_err,
            ARCX_ERR_INVALID_ARGUMENT,
            -1,
            ARCX_OS_ERR_DOMAIN_NONE,
            0,
            "limits_init",
            "limits",
            "NULL arcx_resource_limits pointer",
            ""
        );
        return ARCX_STATUS_ERROR;
    }
    if (struct_size != (uint32_t)sizeof(*limits)) {
        arcx_error_set(
            out_err,
            ARCX_ERR_INVALID_ARGUMENT,
            -2,
            ARCX_OS_ERR_DOMAIN_NONE,
            0,
            "limits_init",
            "struct_size",
            "arcx_resource_limits struct_size mismatch",
            ""
        );
        return ARCX_STATUS_ERROR;
    }
    arcx_fill_default_limits(limits);
    return ARCX_STATUS_OK;
}

arcx_result_status ARCX_CALL arcx_context_options_init(
    arcx_context_options *opts,
    uint32_t struct_size,
    arcx_error **out_err
) {
    if (out_err != NULL) {
        *out_err = NULL;
    }
    if (opts == NULL) {
        arcx_error_set(
            out_err,
            ARCX_ERR_INVALID_ARGUMENT,
            -1,
            ARCX_OS_ERR_DOMAIN_NONE,
            0,
            "context_options_init",
            "opts",
            "NULL arcx_context_options pointer",
            ""
        );
        return ARCX_STATUS_ERROR;
    }
    if (struct_size != (uint32_t)sizeof(*opts)) {
        arcx_error_set(
            out_err,
            ARCX_ERR_INVALID_ARGUMENT,
            -2,
            ARCX_OS_ERR_DOMAIN_NONE,
            0,
            "context_options_init",
            "struct_size",
            "arcx_context_options struct_size mismatch",
            ""
        );
        return ARCX_STATUS_ERROR;
    }
    memset(opts, 0, sizeof(*opts));
    opts->struct_size = struct_size;
    opts->version = ARCX_API_DRAFT_VERSION;
    arcx_fill_default_limits(&opts->limits);
    return ARCX_STATUS_OK;
}

arcx_context * ARCX_CALL arcx_context_create(
    const arcx_context_options *opts,
    arcx_error **out_err
) {
    if (out_err != NULL) {
        *out_err = NULL;
    }
    if (arcx_global_init(out_err) != ARCX_STATUS_OK) {
        return NULL;
    }

    arcx_context_options eff;
    arcx_context_options_init(&eff, (uint32_t)sizeof(eff), NULL);

    if (opts != NULL) {
        if (opts->struct_size != (uint32_t)sizeof(*opts)) {
            arcx_error_set(
                out_err,
                ARCX_ERR_INVALID_ARGUMENT,
                -2,
                ARCX_OS_ERR_DOMAIN_NONE,
                0,
                "context_create",
                "opts.struct_size",
                "arcx_context_options struct_size mismatch",
                ""
            );
            return NULL;
        }
        if (opts->version != ARCX_API_DRAFT_VERSION) {
            arcx_error_set(
                out_err,
                ARCX_ERR_INVALID_ARGUMENT,
                -3,
                ARCX_OS_ERR_DOMAIN_NONE,
                0,
                "context_create",
                "opts.version",
                "Unsupported arcx_context_options version",
                ""
            );
            return NULL;
        }

        eff.flags = opts->flags;
        eff.log_cb = opts->log_cb;
        eff.log_user_data = opts->log_user_data;

        if (opts->limits.struct_size != 0u || opts->limits.version != 0u) {
            if (arcx_validate_limits_struct(&opts->limits, out_err) != 0) {
                return NULL;
            }
            eff.limits = opts->limits;
        } else {
            /* If nested limits header was left zeroed, reject non-zero stray limit fields */
            arcx_resource_limits zero_limits;
            memset(&zero_limits, 0, sizeof(zero_limits));
            if (memcmp(&opts->limits, &zero_limits, sizeof(zero_limits)) != 0) {
                arcx_error_set(
                    out_err,
                    ARCX_ERR_INVALID_ARGUMENT,
                    -2,
                    ARCX_OS_ERR_DOMAIN_NONE,
                    0,
                    "context_create",
                    "opts.limits",
                    "Non-zero resource limits require initialized struct_size and version",
                    ""
                );
                return NULL;
            }
        }
    }

    arcx_context *ctx = (arcx_context *)calloc(1u, sizeof(*ctx));
    if (ctx == NULL) {
        arcx_error_set(
            out_err,
            ARCX_ERR_INTERNAL,
            -12,
            ARCX_OS_ERR_DOMAIN_NONE,
            0,
            "context_create",
            "calloc",
            "Out of memory allocating arcx_context",
            ""
        );
        return NULL;
    }

    arcx_plat_atomic_flag_init(&ctx->cancel_flag, 0);
    ctx->flags = eff.flags;
    ctx->limits = eff.limits;
    ctx->log_cb = eff.log_cb;
    ctx->log_user_data = eff.log_user_data;
    return ctx;
}

void ARCX_CALL arcx_context_destroy(arcx_context *ctx) {
    if (ctx == NULL) {
        return;
    }
    free(ctx);
}

arcx_result_status ARCX_CALL arcx_context_get_limits(
    const arcx_context *ctx,
    arcx_resource_limits *out_limits,
    arcx_error **out_err
) {
    if (out_err != NULL) {
        *out_err = NULL;
    }
    if (ctx == NULL || out_limits == NULL) {
        arcx_error_set(
            out_err,
            ARCX_ERR_INVALID_ARGUMENT,
            -1,
            ARCX_OS_ERR_DOMAIN_NONE,
            0,
            "context_get_limits",
            "arguments",
            "NULL argument passed to arcx_context_get_limits",
            ""
        );
        return ARCX_STATUS_ERROR;
    }
    *out_limits = ctx->limits;
    return ARCX_STATUS_OK;
}

void ARCX_CALL arcx_context_request_cancel(arcx_context *ctx) {
    if (ctx == NULL) {
        return;
    }
    arcx_plat_atomic_flag_set_release(&ctx->cancel_flag);
}

int32_t ARCX_CALL arcx_context_is_cancelled(const arcx_context *ctx) {
    if (ctx == NULL) {
        return 0;
    }
    return arcx_plat_atomic_flag_load_acquire(&ctx->cancel_flag);
}

arcx_result_status ARCX_CALL arcx_context_reset_cancel(
    arcx_context *ctx,
    arcx_error **out_err
) {
    if (out_err != NULL) {
        *out_err = NULL;
    }
    if (ctx == NULL) {
        arcx_error_set(
            out_err,
            ARCX_ERR_INVALID_ARGUMENT,
            -1,
            ARCX_OS_ERR_DOMAIN_NONE,
            0,
            "context_reset_cancel",
            "ctx",
            "NULL arcx_context pointer",
            ""
        );
        return ARCX_STATUS_ERROR;
    }
    arcx_plat_atomic_flag_clear_seq(&ctx->cancel_flag);
    return ARCX_STATUS_OK;
}

arcx_result_status ARCX_CALL arcx_context_check_checkpoint(
    const arcx_context *ctx,
    uint64_t start_ns,
    arcx_error **out_err
) {
    if (out_err != NULL) {
        *out_err = NULL;
    }
    if (ctx == NULL) {
        arcx_error_set(
            out_err,
            ARCX_ERR_INVALID_ARGUMENT,
            -1,
            ARCX_OS_ERR_DOMAIN_NONE,
            0,
            "checkpoint",
            "ctx",
            "NULL arcx_context pointer",
            ""
        );
        return ARCX_STATUS_ERROR;
    }
    if (arcx_plat_atomic_flag_load_acquire(&ctx->cancel_flag) != 0) {
        arcx_error_set(
            out_err,
            ARCX_ERR_CANCELLED,
            -11,
            ARCX_OS_ERR_DOMAIN_NONE,
            0,
            "checkpoint",
            "cancel_flag",
            "Operation cancelled at cooperative checkpoint",
            ""
        );
        return ARCX_STATUS_CANCELLED;
    }
    if (start_ns > 0u && ctx->limits.max_elapsed_ms > 0u) {
        uint64_t now_ns = arcx_plat_monotonic_now_ns();
        uint64_t elapsed_ns = (now_ns >= start_ns) ? (now_ns - start_ns) : 0u;
        if ((elapsed_ns / UINT64_C(1000000)) >= ctx->limits.max_elapsed_ms) {
            arcx_error_set(
                out_err,
                ARCX_ERR_RESOURCE_LIMIT,
                -7,
                ARCX_OS_ERR_DOMAIN_NONE,
                0,
                "checkpoint",
                "max_elapsed_ms",
                "Operation exceeded configured monotonic deadline",
                ""
            );
            return ARCX_STATUS_ERROR;
        }
    }
    return ARCX_STATUS_OK;
}

uint64_t ARCX_CALL arcx_context_monotonic_now_ns(void) {
    return arcx_plat_monotonic_now_ns();
}
