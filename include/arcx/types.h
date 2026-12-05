#ifndef ARCX_TYPES_H
#define ARCX_TYPES_H

/*
 * ARCX P1-02A Core Types & Status/Category Draft Header.
 *
 * WARNING: PUBLIC C API IS UNFROZEN (ARCX_API_FROZEN == 0, 0.1.0-dev).
 * Strictly zero third-party (libarchive/utf8proc) or OS platform headers exposed.
 */

#include <stddef.h>
#include <stdint.h>

#include "arcx/export.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ARCX_API_DRAFT_VERSION 1u

/* Orthogonal operation outcome (ERROR_MODEL.md & API_DESIGN.md) */
typedef enum arcx_result_status {
    ARCX_STATUS_OK = 0,
    ARCX_STATUS_PARTIAL_SUCCESS = 1,
    ARCX_STATUS_CANCELLED = 2,
    ARCX_STATUS_ERROR = 3
} arcx_result_status;

/* Orthogonal root-cause error categories (numeric values align with ERROR_MODEL.md CLI mapping) */
typedef enum arcx_error_category {
    ARCX_ERR_NONE = 0,
    ARCX_ERR_INVALID_ARGUMENT = 2,
    ARCX_ERR_UNSUPPORTED_FORMAT = 3,
    ARCX_ERR_INVALID_ARCHIVE = 4,
    ARCX_ERR_IO = 5,
    ARCX_ERR_SECURITY_REJECTED = 6,
    ARCX_ERR_RESOURCE_LIMIT = 7,
    ARCX_ERR_BACKEND_UNAVAILABLE = 8,
    ARCX_ERR_BACKEND_FAILURE = 9,
    ARCX_ERR_CONFLICT = 10,
    ARCX_ERR_CANCELLED = 11,
    ARCX_ERR_AUTH_REQUIRED = 13,
    ARCX_ERR_INTERNAL = 70
} arcx_error_category;

/* Platform native error-code domain (avoids leaking OS headers) */
typedef enum arcx_os_error_domain {
    ARCX_OS_ERR_DOMAIN_NONE = 0,
    ARCX_OS_ERR_DOMAIN_POSIX_ERRNO = 1,
    ARCX_OS_ERR_DOMAIN_WIN32_ERROR = 2
} arcx_os_error_domain;

/*
 * Multi-dimensional defensive resource budget (RESOURCE_AND_CONCURRENCY.md).
 * - When initialized via `arcx_resource_limits_init()`, all limits receive safe defaults.
 * - For `max_threads` in 0.1 Core Skeleton:
 *     - `0`: selects the 0.1 single-thread default (normalized to `1` on context creation).
 *     - `1`: explicit single-thread limit.
 *     - `> 1`: rejected with ARCX_ERR_INVALID_ARGUMENT.
 */
typedef struct arcx_resource_limits {
    uint32_t struct_size;
    uint32_t version;
    uint64_t max_entries;
    uint64_t max_file_size_bytes;
    uint64_t max_total_size_bytes;
    uint64_t max_sparse_logical_bytes;
    uint64_t max_metadata_bytes;
    uint64_t max_codec_memory_bytes;
    uint64_t max_output_buffer_bytes;
    uint32_t max_path_length;
    uint32_t max_directory_depth;
    uint32_t max_compression_ratio;
    uint32_t max_threads;
    uint64_t max_elapsed_ms;
} arcx_resource_limits;

#ifdef __cplusplus
}
#endif

#endif /* ARCX_TYPES_H */
