#include <arcx/version.h>

#include <stdio.h>
#include <string.h>

int main(void) {
    arcx_version_info info;
    memset(&info, 0, sizeof(info));
    info.struct_size = (uint32_t)sizeof(info);

    if (arcx_get_version_info(&info) != 0) {
        fprintf(stderr, "FAIL: arcx_get_version_info returned error\n");
        return 1;
    }
    if (info.abi_frozen != 0u || strcmp(info.api_status, "UNFROZEN") != 0 ||
        strcmp(info.version_string, "0.1.0-dev") != 0) {
        fprintf(stderr, "FAIL: unexpected unfrozen version metadata\n");
        return 1;
    }
    printf("[Consumer C11] version=%s status=%s frozen=%u PASS\n",
           info.version_string, info.api_status, info.abi_frozen);
    return 0;
}
