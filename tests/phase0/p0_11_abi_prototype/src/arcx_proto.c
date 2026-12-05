#include "arcx_proto/arcx_proto.h"

#include <stdalign.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct arcx_proto_ctx {
    uint64_t budget;
    int32_t threads;
    uint32_t flags;
};

/* Deliberately unexported internal helper: must NOT appear in nm -D --defined-only */
int arcx_internal_unexported_helper(int x);
int arcx_internal_unexported_helper(int x) {
    return x + 42;
}

uint32_t ARCX_PROTO_CALL arcx_proto_abi_version(void) {
    return ((uint32_t)ARCX_PROTO_ABI_MAJOR << 16u) |
           ((uint32_t)ARCX_PROTO_ABI_MINOR << 8u) |
           (uint32_t)ARCX_PROTO_ABI_PATCH;
}

const char * ARCX_PROTO_CALL arcx_proto_version_string(void) {
    return "0.0.1-phase0-abi-c11";
}

arcx_proto_status_t ARCX_PROTO_CALL arcx_proto_options_init(
    arcx_proto_options_t *opts,
    uint32_t struct_size) {
    if (!opts) return ARCX_PROTO_ERR_INVALID_ARG;
    if (struct_size != (uint32_t)sizeof(arcx_proto_options_t)) {
        return ARCX_PROTO_ERR_STRUCT_SIZE;
    }
    memset(opts, 0, sizeof(*opts));
    opts->struct_size = struct_size;
    opts->max_bytes_budget = (uint64_t)64u * 1024u * 1024u;
    opts->requested_threads = 1;
    return ARCX_PROTO_OK;
}

arcx_proto_ctx_t * ARCX_PROTO_CALL arcx_proto_ctx_create(
    const arcx_proto_options_t *opts,
    arcx_proto_i32_status_t *out_status) {
    arcx_proto_status_t st = ARCX_PROTO_OK;
    arcx_proto_ctx_t *ctx = NULL;

    if (!opts) {
        st = ARCX_PROTO_ERR_INVALID_ARG;
        goto cleanup;
    }
    if (opts->struct_size != (uint32_t)sizeof(arcx_proto_options_t)) {
        st = ARCX_PROTO_ERR_STRUCT_SIZE;
        goto cleanup;
    }
    ctx = calloc(1, sizeof(*ctx));
    if (!ctx) {
        st = ARCX_PROTO_ERR_NOMEM;
        goto cleanup;
    }
    ctx->budget = opts->max_bytes_budget;
    ctx->threads = (int32_t)arcx_internal_unexported_helper(opts->requested_threads) - 42;
    ctx->flags = opts->flags;

cleanup:
    if (out_status) *out_status = (arcx_proto_i32_status_t)st;
    return ctx;
}

void ARCX_PROTO_CALL arcx_proto_ctx_destroy(arcx_proto_ctx_t *ctx) {
    free(ctx);
}

arcx_proto_status_t ARCX_PROTO_CALL arcx_proto_ctx_query_budget(
    const arcx_proto_ctx_t *ctx,
    uint64_t *out_budget,
    int32_t *out_threads) {
    if (!ctx || !out_budget || !out_threads) return ARCX_PROTO_ERR_INVALID_ARG;
    *out_budget = ctx->budget;
    *out_threads = ctx->threads;
    return ARCX_PROTO_OK;
}

char * ARCX_PROTO_CALL arcx_proto_alloc_summary(const arcx_proto_ctx_t *ctx) {
    if (!ctx) return NULL;
    char *s = malloc(128);
    if (!s) return NULL;
    snprintf(s, 128, "backend=c11 budget=%llu threads=%d flags=0x%x",
             (unsigned long long)ctx->budget, ctx->threads, ctx->flags);
    return s;
}

void ARCX_PROTO_CALL arcx_proto_free(void *ptr) {
    free(ptr);
}

void ARCX_PROTO_CALL arcx_proto_get_layout(arcx_proto_layout_probe_t *out) {
    if (!out) return;
    out->size_options = (uint32_t)sizeof(arcx_proto_options_t);
    out->align_options = (uint32_t)alignof(arcx_proto_options_t);
    out->off_flags = (uint32_t)offsetof(arcx_proto_options_t, flags);
    out->off_budget = (uint32_t)offsetof(arcx_proto_options_t, max_bytes_budget);
    out->off_threads = (uint32_t)offsetof(arcx_proto_options_t, requested_threads);
    out->size_enum = (uint32_t)sizeof(arcx_proto_status_t);
}
