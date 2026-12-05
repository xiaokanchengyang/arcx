#include "arcx/error.h"
#include "core/error_internal.h"

#include <stdlib.h>
#include <string.h>

#define ARCX_MAX_CAUSE_CHAIN_NODES 4u

struct arcx_error {
    arcx_error_category category;
    int32_t code;
    arcx_os_error_domain os_domain;
    int64_t os_code;
    char *stage;
    char *source;
    char *message;
    char *detail;
    struct arcx_error *cause;
};

static char *arcx_dup_or_empty(const char *s) {
    const char *src = (s != NULL) ? s : "";
    size_t len = strlen(src);
    char *copy = (char *)malloc(len + 1u);
    if (copy == NULL) {
        return NULL;
    }
    if (len > 0u) {
        memcpy(copy, src, len);
    }
    copy[len] = '\0';
    return copy;
}

static int arcx_is_valid_error_category(arcx_error_category category) {
    switch (category) {
        case ARCX_ERR_INVALID_ARGUMENT:
        case ARCX_ERR_UNSUPPORTED_FORMAT:
        case ARCX_ERR_INVALID_ARCHIVE:
        case ARCX_ERR_IO:
        case ARCX_ERR_SECURITY_REJECTED:
        case ARCX_ERR_RESOURCE_LIMIT:
        case ARCX_ERR_BACKEND_UNAVAILABLE:
        case ARCX_ERR_BACKEND_FAILURE:
        case ARCX_ERR_CONFLICT:
        case ARCX_ERR_CANCELLED:
        case ARCX_ERR_AUTH_REQUIRED:
        case ARCX_ERR_INTERNAL:
            return 1;
        case ARCX_ERR_NONE:
        default:
            return 0;
    }
}

static int arcx_is_valid_os_error_domain(arcx_os_error_domain domain) {
    switch (domain) {
        case ARCX_OS_ERR_DOMAIN_NONE:
        case ARCX_OS_ERR_DOMAIN_POSIX_ERRNO:
        case ARCX_OS_ERR_DOMAIN_WIN32_ERROR:
            return 1;
        default:
            return 0;
    }
}

arcx_error * ARCX_CALL arcx_error_create(
    arcx_error_category category,
    int32_t code,
    arcx_os_error_domain os_domain,
    int64_t os_code,
    const char *stage,
    const char *source,
    const char *message,
    const char *detail
) {
    if (category == ARCX_ERR_NONE ||
        !arcx_is_valid_error_category(category) ||
        !arcx_is_valid_os_error_domain(os_domain)) {
        return NULL;
    }
    arcx_error *err = (arcx_error *)calloc(1u, sizeof(*err));
    if (err == NULL) {
        return NULL;
    }

    err->category = category;
    err->code = code;
    err->os_domain = os_domain;
    err->os_code = os_code;
    err->stage = arcx_dup_or_empty(stage);
    err->source = arcx_dup_or_empty(source);
    err->message = arcx_dup_or_empty(message);
    err->detail = arcx_dup_or_empty(detail);
    err->cause = NULL;

    if (err->stage == NULL || err->source == NULL ||
        err->message == NULL || err->detail == NULL) {
        arcx_error_free(err);
        return NULL;
    }
    return err;
}

void ARCX_CALL arcx_error_free(arcx_error *err) {
    arcx_error *cur = err;
    while (cur != NULL) {
        arcx_error *next = cur->cause;
        free(cur->stage);
        free(cur->source);
        free(cur->message);
        free(cur->detail);
        free(cur);
        cur = next;
    }
}

arcx_result_status ARCX_CALL arcx_error_attach_cause(
    arcx_error *err,
    arcx_error *cause
) {
    if (err == NULL || cause == NULL || err == cause || err->cause != NULL) {
        return ARCX_STATUS_ERROR;
    }

    uint32_t cause_nodes = 0u;
    for (const arcx_error *p = cause; p != NULL; p = p->cause) {
        if (p == err) {
            return ARCX_STATUS_ERROR;
        }
        cause_nodes += 1u;
        if (cause_nodes >= ARCX_MAX_CAUSE_CHAIN_NODES) {
            /* Total depth with `err` (1 + cause_nodes) would exceed cap 4 */
            return ARCX_STATUS_ERROR;
        }
    }

    err->cause = cause;
    return ARCX_STATUS_OK;
}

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
) {
    if (out_err == NULL) {
        return;
    }
    *out_err = arcx_error_create(
        category, code, os_domain, os_code, stage, source, message, detail
    );
}

arcx_error_category ARCX_CALL arcx_error_get_category(const arcx_error *err) {
    return (err != NULL) ? err->category : ARCX_ERR_NONE;
}

int32_t ARCX_CALL arcx_error_get_code(const arcx_error *err) {
    return (err != NULL) ? err->code : 0;
}

arcx_os_error_domain ARCX_CALL arcx_error_get_os_domain(const arcx_error *err) {
    return (err != NULL) ? err->os_domain : ARCX_OS_ERR_DOMAIN_NONE;
}

int64_t ARCX_CALL arcx_error_get_os_code(const arcx_error *err) {
    return (err != NULL) ? err->os_code : 0;
}

const char * ARCX_CALL arcx_error_get_stage(const arcx_error *err) {
    return (err != NULL && err->stage != NULL) ? err->stage : "";
}

const char * ARCX_CALL arcx_error_get_source(const arcx_error *err) {
    return (err != NULL && err->source != NULL) ? err->source : "";
}

const char * ARCX_CALL arcx_error_get_message(const arcx_error *err) {
    return (err != NULL && err->message != NULL) ? err->message : "";
}

const char * ARCX_CALL arcx_error_get_detail(const arcx_error *err) {
    return (err != NULL && err->detail != NULL) ? err->detail : "";
}

const arcx_error * ARCX_CALL arcx_error_get_cause(const arcx_error *err) {
    return (err != NULL) ? err->cause : NULL;
}

const char * ARCX_CALL arcx_result_status_name(arcx_result_status status) {
    switch (status) {
        case ARCX_STATUS_OK:              return "OK";
        case ARCX_STATUS_PARTIAL_SUCCESS: return "PARTIAL_SUCCESS";
        case ARCX_STATUS_CANCELLED:       return "CANCELLED";
        case ARCX_STATUS_ERROR:           return "ERROR";
        default:                          return "UNKNOWN";
    }
}

const char * ARCX_CALL arcx_error_category_name(arcx_error_category category) {
    switch (category) {
        case ARCX_ERR_NONE:                return "NONE";
        case ARCX_ERR_INVALID_ARGUMENT:    return "INVALID_ARGUMENT";
        case ARCX_ERR_UNSUPPORTED_FORMAT:  return "UNSUPPORTED_FORMAT";
        case ARCX_ERR_INVALID_ARCHIVE:     return "INVALID_ARCHIVE";
        case ARCX_ERR_IO:                  return "IO";
        case ARCX_ERR_SECURITY_REJECTED:   return "SECURITY_REJECTED";
        case ARCX_ERR_RESOURCE_LIMIT:      return "RESOURCE_LIMIT";
        case ARCX_ERR_BACKEND_UNAVAILABLE: return "BACKEND_UNAVAILABLE";
        case ARCX_ERR_BACKEND_FAILURE:     return "BACKEND_FAILURE";
        case ARCX_ERR_CONFLICT:            return "CONFLICT";
        case ARCX_ERR_CANCELLED:           return "CANCELLED";
        case ARCX_ERR_AUTH_REQUIRED:       return "AUTH_REQUIRED";
        case ARCX_ERR_INTERNAL:            return "INTERNAL";
        default:                           return "UNKNOWN";
    }
}

const char * ARCX_CALL arcx_os_error_domain_name(arcx_os_error_domain domain) {
    switch (domain) {
        case ARCX_OS_ERR_DOMAIN_NONE:        return "NONE";
        case ARCX_OS_ERR_DOMAIN_POSIX_ERRNO: return "POSIX_ERRNO";
        case ARCX_OS_ERR_DOMAIN_WIN32_ERROR: return "WIN32_ERROR";
        default:                             return "UNKNOWN";
    }
}
