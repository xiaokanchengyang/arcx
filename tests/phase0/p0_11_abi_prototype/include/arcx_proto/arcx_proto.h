#ifndef ARCX_PROTO_H
#define ARCX_PROTO_H

/*
 * PHASE 0 ABI PROTOTYPE HEADER ONLY - NOT FINAL FROZEN PUBLIC API.
 * Strictly zero third-party or OS-specific header dependencies.
 */

#include <stddef.h>
#include <stdint.h>

#include "arcx_proto/export.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ARCX_PROTO_ABI_MAJOR 0u
#define ARCX_PROTO_ABI_MINOR 0u
#define ARCX_PROTO_ABI_PATCH 1u

typedef enum arcx_proto_status {
    ARCX_PROTO_OK = 0,
    ARCX_PROTO_ERR_INVALID_ARG = -1,
    ARCX_PROTO_ERR_STRUCT_SIZE = -2,
    ARCX_PROTO_ERR_NOMEM = -3,
    ARCX_PROTO_ERR_INTERNAL = -70
} arcx_proto_status_t;

/* Explicit fixed-width status integer in ABI structs avoids compiler enum width variance */
typedef int32_t arcx_proto_i32_status_t;

typedef struct arcx_proto_ctx arcx_proto_ctx_t;

typedef struct arcx_proto_options {
    uint32_t struct_size;
    uint32_t flags;
    uint64_t max_bytes_budget;
    int32_t requested_threads;
    uint32_t reserved0;
} arcx_proto_options_t;

typedef struct arcx_proto_layout_probe {
    uint32_t size_options;
    uint32_t align_options;
    uint32_t off_flags;
    uint32_t off_budget;
    uint32_t off_threads;
    uint32_t size_enum;
} arcx_proto_layout_probe_t;

ARCX_PROTO_API uint32_t ARCX_PROTO_CALL arcx_proto_abi_version(void);
ARCX_PROTO_API const char * ARCX_PROTO_CALL arcx_proto_version_string(void);

ARCX_PROTO_API arcx_proto_status_t ARCX_PROTO_CALL arcx_proto_options_init(
    arcx_proto_options_t *opts,
    uint32_t struct_size
);

ARCX_PROTO_API arcx_proto_ctx_t * ARCX_PROTO_CALL arcx_proto_ctx_create(
    const arcx_proto_options_t *opts,
    arcx_proto_i32_status_t *out_status
);

ARCX_PROTO_API void ARCX_PROTO_CALL arcx_proto_ctx_destroy(arcx_proto_ctx_t *ctx);

ARCX_PROTO_API arcx_proto_status_t ARCX_PROTO_CALL arcx_proto_ctx_query_budget(
    const arcx_proto_ctx_t *ctx,
    uint64_t *out_budget,
    int32_t *out_threads
);

/* Allocation/free ownership boundary: strings allocated by lib must be freed via arcx_proto_free */
ARCX_PROTO_API char * ARCX_PROTO_CALL arcx_proto_alloc_summary(const arcx_proto_ctx_t *ctx);
ARCX_PROTO_API void ARCX_PROTO_CALL arcx_proto_free(void *ptr);

/* Inspect ABI struct offsets/sizes as seen inside compiled library */
ARCX_PROTO_API void ARCX_PROTO_CALL arcx_proto_get_layout(arcx_proto_layout_probe_t *out);

#ifdef __cplusplus
}
#endif

#endif /* ARCX_PROTO_H */
