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

/*
 * P1-02B Path Engine Draft Types & Stable Diagnostic Error Subcodes (UNFROZEN).
 * Zero exported functions added here; preserves exact 30-symbol ABI whitelist.
 *
 * Subcode boundary contract:
 * - 1101..1404: Stable machine-readable path/collision diagnostic subcodes
 *   returned via `arcx_error_get_code()` matching their mapped `arcx_error_category`.
 * - >= 1500: Internal runtime diagnostic codes (e.g. OOM / RNG failure -> ARCX_ERR_INTERNAL).
 */
typedef enum arcx_path_error_code {
    ARCX_PERR_NONE = 0,

    /* 11xx -> ARCX_ERR_INVALID_ARGUMENT (2) */
    ARCX_PERR_EMPTY_PATH = 1101,
    ARCX_PERR_EMPTY_COMPONENTS = 1102,
    ARCX_PERR_INVALID_ARG = 1103,
    ARCX_PERR_FILE_TRAILING_SLASH = 1104,

    /* 12xx -> ARCX_ERR_SECURITY_REJECTED (6) */
    ARCX_PERR_EMBEDDED_NUL = 1201,
    ARCX_PERR_BACKSLASH_SEP = 1202,
    ARCX_PERR_WIN_DRIVE_PREFIX = 1203,
    ARCX_PERR_ABSOLUTE_PATH = 1204,
    ARCX_PERR_TRAVERSAL_DOT = 1205,
    ARCX_PERR_INVALID_UTF8 = 1206,
    ARCX_PERR_WIN_ILLEGAL_CHAR = 1207,
    ARCX_PERR_WIN_RESERVED = 1208,
    ARCX_PERR_TRAILING_SPACE_DOT = 1209,

    /* 13xx -> ARCX_ERR_RESOURCE_LIMIT (7) */
    ARCX_PERR_PATH_TOO_LONG = 1301,
    ARCX_PERR_DEPTH_EXCEEDED = 1302,
    ARCX_PERR_ENTRIES_EXCEEDED = 1303,
    ARCX_PERR_DIR_CHILDREN_LIMIT = 1304,
    ARCX_PERR_HASH_PROBE_BUDGET = 1305,
    ARCX_PERR_TRIE_NODES_EXCEEDED = 1306,

    /* 14xx -> ARCX_ERR_CONFLICT (10) */
    ARCX_PERR_COLLISION_EXACT = 1401,
    ARCX_PERR_COLLISION_CASE = 1402,
    ARCX_PERR_COLLISION_UNICODE_NORM = 1403,
    ARCX_PERR_COLLISION_FILE_DIR = 1404
} arcx_path_error_code;

/* Actual encoding of bytes stored in `raw_bytes` (never mislabeled as UTF-16). */
typedef enum arcx_path_encoding {
    ARCX_PATH_ENC_UNKNOWN = 0,
    ARCX_PATH_ENC_UTF8 = 1,
    ARCX_PATH_ENC_RAW_POSIX = 2
} arcx_path_encoding;

/* Optional source-origin provenance for caller input. */
typedef enum arcx_path_source_encoding {
    ARCX_PATH_SRC_BYTES = 0,
    ARCX_PATH_SRC_WIN32_UTF16 = 1
} arcx_path_source_encoding;

/* Canonical target filesystem path policy profiles. */
typedef enum arcx_path_policy {
    ARCX_PATH_POLICY_POSIX_BYTES = 1,
    ARCX_PATH_POLICY_NTFS_WIN32 = 2,
    ARCX_PATH_POLICY_MACOS_APFS = 3,
    ARCX_PATH_POLICY_CROSS_STRICT = 4
} arcx_path_policy;

/* Pure caller input descriptor (contains NO `display_utf8` and NO `encoding`). */
typedef struct arcx_path_input {
    uint32_t struct_size;
    uint32_t version;
    const uint8_t *raw_bytes;
    size_t raw_len;
    uint8_t is_dir;
    uint8_t source_encoding;
    uint8_t reserved[6];
} arcx_path_input;

/* Non-owning read-only borrowed view produced exclusively by libarcx internals. */
typedef struct arcx_path_view {
    const uint8_t *raw_bytes;
    size_t raw_len;
    arcx_path_encoding encoding;
    const char *display_utf8;
} arcx_path_view;

#ifdef __cplusplus
}
#endif

#endif /* ARCX_TYPES_H */
