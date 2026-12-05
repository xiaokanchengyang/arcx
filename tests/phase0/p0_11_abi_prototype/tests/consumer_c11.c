#include "arcx_proto/arcx_proto.h"

#include <stdalign.h>
#include <stdio.h>

int main(void) {
    printf("[C11 Consumer] version=%s abi=0x%06x\n",
           arcx_proto_version_string(), arcx_proto_abi_version());

    arcx_proto_options_t bad_opts;
    if (arcx_proto_options_init(&bad_opts, 4u) != ARCX_PROTO_ERR_STRUCT_SIZE) {
        fprintf(stderr, "FAIL: struct_size guard did not trigger\n");
        return 1;
    }

    arcx_proto_options_t opts;
    if (arcx_proto_options_init(&opts, (uint32_t)sizeof(opts)) != ARCX_PROTO_OK) return 1;
    opts.flags = 0x5Au;
    opts.max_bytes_budget = (uint64_t)128u * 1024u * 1024u;
    opts.requested_threads = 4;

    arcx_proto_i32_status_t st = ARCX_PROTO_ERR_INTERNAL;
    arcx_proto_ctx_t *ctx = arcx_proto_ctx_create(&opts, &st);
    if (!ctx || st != ARCX_PROTO_OK) {
        fprintf(stderr, "FAIL: ctx_create st=%d\n", (int)st);
        return 1;
    }

    uint64_t b = 0;
    int32_t t = 0;
    if (arcx_proto_ctx_query_budget(ctx, &b, &t) != ARCX_PROTO_OK ||
        b != (uint64_t)128u * 1024u * 1024u || t != 4) {
        fprintf(stderr, "FAIL: query_budget mismatch\n");
        arcx_proto_ctx_destroy(ctx);
        return 1;
    }

    char *summary = arcx_proto_alloc_summary(ctx);
    printf("[C11 Consumer] summary=\"%s\"\n", summary ? summary : "NULL");
    arcx_proto_free(summary);

    arcx_proto_layout_probe_t lib_lay;
    arcx_proto_get_layout(&lib_lay);
    if (lib_lay.size_options != (uint32_t)sizeof(arcx_proto_options_t) ||
        lib_lay.align_options != (uint32_t)alignof(arcx_proto_options_t) ||
        lib_lay.off_flags != (uint32_t)offsetof(arcx_proto_options_t, flags) ||
        lib_lay.off_budget != (uint32_t)offsetof(arcx_proto_options_t, max_bytes_budget) ||
        lib_lay.off_threads != (uint32_t)offsetof(arcx_proto_options_t, requested_threads) ||
        lib_lay.size_enum != (uint32_t)sizeof(arcx_proto_status_t)) {
        fprintf(stderr, "FAIL: C11 layout mismatch!\n");
        arcx_proto_ctx_destroy(ctx);
        return 1;
    }
    printf("[C11 Consumer] layout_match=YES sizeof(opts)=%u align=%u sizeof(enum)=%u\n",
           lib_lay.size_options, lib_lay.align_options, lib_lay.size_enum);

    arcx_proto_ctx_destroy(ctx);
    return 0;
}
