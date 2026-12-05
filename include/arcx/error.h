#ifndef ARCX_ERROR_H
#define ARCX_ERROR_H

/*
 * ARCX P1-02A Error Model Public Header (UNFROZEN).
 *
 * Output-error convention:
 * - Any API accepting `arcx_error **out_err` sets `*out_err = NULL` immediately on entry
 *   whenever `out_err != NULL`.
 * - On `ARCX_STATUS_OK` (including non-fatal warnings in later phases) or
 *   `ARCX_STATUS_PARTIAL_SUCCESS` without top-level failure, `*out_err` stays `NULL`.
 * - On failure, `*out_err` receives a newly allocated `arcx_error *` owned by the caller
 *   and freed strictly via `arcx_error_free()`. If `arcx_error` allocation itself fails
 *   under OOM, `*out_err` remains `NULL` while the API still returns failure status (`ERROR` / `NULL`).
 */

#include "arcx/types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct arcx_error arcx_error;

/*
 * Allocates a structured error object owned by the caller (free with arcx_error_free).
 * String inputs are copied internally; NULL strings map cleanly to empty strings "".
 *
 * Failure / NULL return distinctions:
 * - `category == ARCX_ERR_NONE`: intentionally represents "no error"; returns NULL cleanly.
 * - Undefined `category` (not in `arcx_error_category`) or undefined `os_domain`
 *   (not in `arcx_os_error_domain`): rejected as invalid input; returns NULL without allocating.
 * - Allocation failure (OOM): cleans up partial buffers and returns NULL safely.
 * High-level APIs accepting `arcx_error **out_err` still signal failure via their returned
 * `arcx_result_status` / NULL object handle even if `*out_err` remains NULL under OOM.
 */
ARCX_API arcx_error * ARCX_CALL arcx_error_create(
    arcx_error_category category,
    int32_t code,
    arcx_os_error_domain os_domain,
    int64_t os_code,
    const char *stage,
    const char *source,
    const char *message,
    const char *detail
);

/* Frees `err` and any attached cause chain (NULL-safe). Caller must NEVER call free(). */
ARCX_API void ARCX_CALL arcx_error_free(arcx_error *err);

/*
 * Transfers ownership of `cause` into `err` (enforces bounded cause depth <= 4).
 * Returns ARCX_STATUS_OK on success (err now owns cause).
 * Returns ARCX_STATUS_ERROR on NULL arguments, self-cycle, or depth > 4 without taking ownership.
 */
ARCX_API arcx_result_status ARCX_CALL arcx_error_attach_cause(
    arcx_error *err,
    arcx_error *cause
);

ARCX_API arcx_error_category ARCX_CALL arcx_error_get_category(const arcx_error *err);
ARCX_API int32_t ARCX_CALL arcx_error_get_code(const arcx_error *err);
ARCX_API arcx_os_error_domain ARCX_CALL arcx_error_get_os_domain(const arcx_error *err);
ARCX_API int64_t ARCX_CALL arcx_error_get_os_code(const arcx_error *err);
ARCX_API const char * ARCX_CALL arcx_error_get_stage(const arcx_error *err);
ARCX_API const char * ARCX_CALL arcx_error_get_source(const arcx_error *err);
ARCX_API const char * ARCX_CALL arcx_error_get_message(const arcx_error *err);
ARCX_API const char * ARCX_CALL arcx_error_get_detail(const arcx_error *err);
ARCX_API const arcx_error * ARCX_CALL arcx_error_get_cause(const arcx_error *err);

/* Human-readable constant labels for logging/diagnostics (never NULL) */
ARCX_API const char * ARCX_CALL arcx_result_status_name(arcx_result_status status);
ARCX_API const char * ARCX_CALL arcx_error_category_name(arcx_error_category category);
ARCX_API const char * ARCX_CALL arcx_os_error_domain_name(arcx_os_error_domain domain);

#ifdef __cplusplus
}
#endif

#endif /* ARCX_ERROR_H */
