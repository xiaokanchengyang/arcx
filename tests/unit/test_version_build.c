#include "arcx/version.h"

#include <stdio.h>
#include <string.h>

#ifndef ARCX_TEST_LINK_MODE
#  define ARCX_TEST_LINK_MODE "unknown"
#endif

int main(void) {
    uint32_t maj = 99u;
    uint32_t min = 99u;
    uint32_t pat = 99u;
    arcx_version_numbers(&maj, &min, &pat);
    if (maj != 0u || min != 1u || pat != 0u) {
        fprintf(stderr, "FAIL: unexpected version numbers %u.%u.%u\n", maj, min, pat);
        return 1;
    }

    const char *vs = arcx_version_string();
    if (vs == NULL || strcmp(vs, "0.1.0-dev") != 0) {
        fprintf(stderr, "FAIL: unexpected version string '%s'\n", vs ? vs : "(null)");
        return 1;
    }

    if (arcx_abi_is_frozen() != 0u) {
        fprintf(stderr, "FAIL: API must report UNFROZEN (0) in P1-01A\n");
        return 1;
    }

    arcx_version_info bad;
    memset(&bad, 0, sizeof(bad));
    bad.struct_size = 4u;
    if (arcx_get_version_info(&bad) != -2) {
        fprintf(stderr, "FAIL: struct_size mismatch check failed\n");
        return 1;
    }

    if (arcx_get_version_info(NULL) != -1) {
        fprintf(stderr, "FAIL: NULL guard check failed\n");
        return 1;
    }

    arcx_version_info info;
    memset(&info, 0, sizeof(info));
    info.struct_size = (uint32_t)sizeof(info);
    if (arcx_get_version_info(&info) != 0) {
        fprintf(stderr, "FAIL: valid arcx_get_version_info failed\n");
        return 1;
    }

    if (info.abi_frozen != 0u || strcmp(info.api_status, "UNFROZEN") != 0 ||
        strcmp(info.version_string, "0.1.0-dev") != 0) {
        fprintf(stderr, "FAIL: invalid version_info fields\n");
        return 1;
    }

    printf("[P1-01A %s] version=%s status=%s frozen=%u OK\n",
           ARCX_TEST_LINK_MODE,
           info.version_string,
           info.api_status,
           info.abi_frozen);
    return 0;
}
