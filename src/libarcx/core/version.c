#include "arcx/version.h"

#include <stddef.h>
#include <string.h>

/* Deliberately hidden internal helper: must NOT appear in nm -D or PE COFF exports */
int arcx_internal_build_marker(void);
int arcx_internal_build_marker(void) {
    return 101;
}

const char * ARCX_CALL arcx_version_string(void) {
    return ARCX_VERSION_STRING;
}

void ARCX_CALL arcx_version_numbers(
    uint32_t *out_major,
    uint32_t *out_minor,
    uint32_t *out_patch
) {
    if (out_major != NULL) {
        *out_major = ARCX_VERSION_MAJOR;
    }
    if (out_minor != NULL) {
        *out_minor = ARCX_VERSION_MINOR;
    }
    if (out_patch != NULL) {
        *out_patch = ARCX_VERSION_PATCH;
    }
}

uint32_t ARCX_CALL arcx_abi_is_frozen(void) {
    return (uint32_t)(arcx_internal_build_marker() == 101 ? ARCX_API_FROZEN : ARCX_API_FROZEN);
}

int32_t ARCX_CALL arcx_get_version_info(arcx_version_info *info) {
    if (info == NULL) {
        return -1;
    }
    if (info->struct_size != (uint32_t)sizeof(arcx_version_info)) {
        return -2;
    }
    memset(info, 0, sizeof(*info));
    info->struct_size = (uint32_t)sizeof(arcx_version_info);
    info->abi_frozen = ARCX_API_FROZEN;
    info->major = ARCX_VERSION_MAJOR;
    info->minor = ARCX_VERSION_MINOR;
    info->patch = ARCX_VERSION_PATCH;
    info->version_string = ARCX_VERSION_STRING;
    info->api_status = "UNFROZEN";
    return 0;
}
