#include "arcx_proto/arcx_proto.h"

#include <cstddef>
#include <cstdio>

int main() {
    std::printf("[C++17 Consumer] version=%s abi=0x%06x\n",
                arcx_proto_version_string(), arcx_proto_abi_version());

    arcx_proto_options_t opts{};
    if (arcx_proto_options_init(&opts, static_cast<uint32_t>(sizeof(opts))) != ARCX_PROTO_OK) {
        return 1;
    }
    opts.flags = 0xA5u;
    opts.max_bytes_budget = 256ull * 1024ull * 1024ull;
    opts.requested_threads = 8;

    arcx_proto_i32_status_t st = ARCX_PROTO_ERR_INTERNAL;
    arcx_proto_ctx_t *ctx = arcx_proto_ctx_create(&opts, &st);
    if (!ctx || st != ARCX_PROTO_OK) {
        std::fprintf(stderr, "FAIL: ctx_create st=%d\n", static_cast<int>(st));
        return 1;
    }

    uint64_t b = 0;
    int32_t t = 0;
    if (arcx_proto_ctx_query_budget(ctx, &b, &t) != ARCX_PROTO_OK ||
        b != 256ull * 1024ull * 1024ull || t != 8) {
        std::fprintf(stderr, "FAIL: query_budget mismatch\n");
        arcx_proto_ctx_destroy(ctx);
        return 1;
    }

    char *summary = arcx_proto_alloc_summary(ctx);
    std::printf("[C++17 Consumer] summary=\"%s\"\n", summary ? summary : "NULL");
    arcx_proto_free(summary);

    arcx_proto_layout_probe_t lib_lay{};
    arcx_proto_get_layout(&lib_lay);
    if (lib_lay.size_options != static_cast<uint32_t>(sizeof(arcx_proto_options_t)) ||
        lib_lay.align_options != static_cast<uint32_t>(alignof(arcx_proto_options_t)) ||
        lib_lay.off_flags != static_cast<uint32_t>(offsetof(arcx_proto_options_t, flags)) ||
        lib_lay.off_budget != static_cast<uint32_t>(offsetof(arcx_proto_options_t, max_bytes_budget)) ||
        lib_lay.off_threads != static_cast<uint32_t>(offsetof(arcx_proto_options_t, requested_threads)) ||
        lib_lay.size_enum != static_cast<uint32_t>(sizeof(arcx_proto_status_t))) {
        std::fprintf(stderr, "FAIL: C++17 layout mismatch!\n");
        arcx_proto_ctx_destroy(ctx);
        return 1;
    }
    std::printf("[C++17 Consumer] layout_match=YES sizeof(opts)=%u align=%u sizeof(enum)=%u\n",
                lib_lay.size_options, lib_lay.align_options, lib_lay.size_enum);

    arcx_proto_ctx_destroy(ctx);
    return 0;
}
