#ifndef ARCX_ERROR_INTERNAL_H
#define ARCX_ERROR_INTERNAL_H

#include "arcx/error.h"

/*
 * Internal helper: initializes `*out_err = NULL` on entry and assigns a newly
 * created error without leaking or crashing when `out_err == NULL` or on OOM.
 */
void arcx_error_set(
    arcx_error **out_err,
    arcx_error_category category,
    int32_t code,
    arcx_os_error_domain os_domain,
    int64_t os_code,
    const char *stage,
    const char *source,
    const char *message,
    const char *detail
);

#endif /* ARCX_ERROR_INTERNAL_H */
