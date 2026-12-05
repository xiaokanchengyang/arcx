#include "arcx_proto/arcx_proto.h"

#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <string>

struct arcx_proto_ctx {
    uint64_t budget{};
    int32_t threads{};
    uint32_t flags{};
    std::string cpp_tag{"cpp17-hidden-impl"};
};

/* Unexported internal C++ symbol: hidden by C++ visibility + version script */
int arcx_cpp_internal_should_be_hidden(int v) {
    return v * 2;
}

extern "C" {

uint32_t ARCX_PROTO_CALL arcx_proto_abi_version(void) {
    return (static_cast<uint32_t>(ARCX_PROTO_ABI_MAJOR) << 16u) |
           (static_cast<uint32_t>(ARCX_PROTO_ABI_MINOR) << 8u) |
           static_cast<uint32_t>(ARCX_PROTO_ABI_PATCH);
}

const char * ARCX_PROTO_CALL arcx_proto_version_string(void) {
    return "0.0.1-phase0-abi-cpp17impl";
}

arcx_proto_status_t ARCX_PROTO_CALL arcx_proto_options_init(
    arcx_proto_options_t *opts,
    uint32_t struct_size) {
    if (!opts) return ARCX_PROTO_ERR_INVALID_ARG;
    if (struct_size != static_cast<uint32_t>(sizeof(arcx_proto_options_t))) {
        return ARCX_PROTO_ERR_STRUCT_SIZE;
    }
    std::memset(opts, 0, sizeof(*opts));
    opts->struct_size = struct_size;
    opts->max_bytes_budget = static_cast<uint64_t>(64u) * 1024u * 1024u;
    opts->requested_threads = 1;
    return ARCX_PROTO_OK;
}

arcx_proto_ctx_t * ARCX_PROTO_CALL arcx_proto_ctx_create(
    const arcx_proto_options_t *opts,
    arcx_proto_i32_status_t *out_status) {
    try {
        if (!opts) {
            if (out_status) *out_status = ARCX_PROTO_ERR_INVALID_ARG;
            return nullptr;
        }
        if (opts->struct_size != static_cast<uint32_t>(sizeof(arcx_proto_options_t))) {
            if (out_status) *out_status = ARCX_PROTO_ERR_STRUCT_SIZE;
            return nullptr;
        }
        auto *ctx = new arcx_proto_ctx();
        ctx->budget = opts->max_bytes_budget;
        ctx->threads = arcx_cpp_internal_should_be_hidden(opts->requested_threads) / 2;
        ctx->flags = opts->flags;
        if (out_status) *out_status = ARCX_PROTO_OK;
        return ctx;
    } catch (const std::bad_alloc &) {
        if (out_status) *out_status = ARCX_PROTO_ERR_NOMEM;
        return nullptr;
    } catch (...) {
        if (out_status) *out_status = ARCX_PROTO_ERR_INTERNAL;
        return nullptr;
    }
}

void ARCX_PROTO_CALL arcx_proto_ctx_destroy(arcx_proto_ctx_t *ctx) {
    delete ctx;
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
    if (!ctx) return nullptr;
    try {
        std::string msg = "backend=" + ctx->cpp_tag +
                          " budget=" + std::to_string(ctx->budget) +
                          " threads=" + std::to_string(ctx->threads);
        char *out = static_cast<char *>(std::malloc(msg.size() + 1u));
        if (!out) return nullptr;
        std::memcpy(out, msg.c_str(), msg.size() + 1u);
        return out;
    } catch (...) {
        return nullptr;
    }
}

void ARCX_PROTO_CALL arcx_proto_free(void *ptr) {
    std::free(ptr);
}

void ARCX_PROTO_CALL arcx_proto_get_layout(arcx_proto_layout_probe_t *out) {
    if (!out) return;
    out->size_options = static_cast<uint32_t>(sizeof(arcx_proto_options_t));
    out->align_options = static_cast<uint32_t>(alignof(arcx_proto_options_t));
    out->off_flags = static_cast<uint32_t>(offsetof(arcx_proto_options_t, flags));
    out->off_budget = static_cast<uint32_t>(offsetof(arcx_proto_options_t, max_bytes_budget));
    out->off_threads = static_cast<uint32_t>(offsetof(arcx_proto_options_t, requested_threads));
    out->size_enum = static_cast<uint32_t>(sizeof(arcx_proto_status_t));
}

} /* extern "C" */
