#include "arcx/version.h"

#include <stdio.h>
#include <string.h>

/*
 * P1-01A Minimal CLI Skeleton.
 * Uses ONLY public UNFROZEN headers (include/arcx/).
 * Contains ZERO compression, extraction, reading, writing, or doctor/formats business logic.
 */
int main(int argc, char **argv) {
    arcx_version_info info;
    memset(&info, 0, sizeof(info));
    info.struct_size = (uint32_t)sizeof(info);

    if (arcx_get_version_info(&info) != 0) {
        fprintf(stderr, "arcx: version query failed\n");
        return 70;
    }

    if (argc == 1 || (argc == 2 && (strcmp(argv[1], "--version") == 0 || strcmp(argv[1], "-V") == 0))) {
        printf("arcx %s (API: %s, milestone: P1-01A build skeleton)\n",
               info.version_string,
               info.api_status);
        return 0;
    }

    if (argc == 2 && (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0)) {
        printf("arcx %s (%s)\nUsage: arcx [--version | --help]\n",
               info.version_string,
               info.api_status);
        return 0;
    }

    fprintf(stderr,
            "arcx: command '%s' is not implemented in P1-01A build skeleton (UNFROZEN)\n",
            argv[1]);
    return 3;
}
