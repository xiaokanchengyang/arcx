#ifndef ARCX_VERSION_H
#define ARCX_VERSION_H

/*
 * ARCX P1-01A Version Query & Build Verification Placeholder.
 *
 * WARNING: PUBLIC C API IS UNFROZEN (ARCX_API_FROZEN == 0, 0.1.0-dev).
 * Do NOT treat any symbol, struct layout, or status code here as final 1.0 ABI.
 * Strictly zero third-party (libarchive/utf8proc) or OS platform headers exposed.
 */

#include <stdint.h>

#include "arcx/export.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ARCX_VERSION_MAJOR 0u
#define ARCX_VERSION_MINOR 1u
#define ARCX_VERSION_PATCH 0u
#define ARCX_VERSION_STRING "0.1.0-dev"

/* Explicitly 0 until Phase 6 (1.0 ABI freeze) */
#define ARCX_API_FROZEN 0u

typedef struct arcx_version_info {
    uint32_t struct_size;
    uint32_t abi_frozen;
    uint32_t major;
    uint32_t minor;
    uint32_t patch;
    uint32_t reserved0;
    const char *version_string;
    const char *api_status;
} arcx_version_info;

/*
 * Returns 0 on success, -1 on NULL argument, -2 on struct_size mismatch.
 * Caller must set info->struct_size = sizeof(arcx_version_info) before calling.
 */
ARCX_API int32_t ARCX_CALL arcx_get_version_info(arcx_version_info *info);

ARCX_API const char * ARCX_CALL arcx_version_string(void);

ARCX_API void ARCX_CALL arcx_version_numbers(
    uint32_t *out_major,
    uint32_t *out_minor,
    uint32_t *out_patch
);

/* Always returns 0 (UNFROZEN) in 0.1.0-dev build skeleton */
ARCX_API uint32_t ARCX_CALL arcx_abi_is_frozen(void);

#ifdef __cplusplus
}
#endif

#endif /* ARCX_VERSION_H */
