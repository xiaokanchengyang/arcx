#include "arcx/arcx.h"
#include <archive.h>

#include <cstdio>
#include <cstring>

int main()
{
    if (arcx_abi_is_frozen() != 0) {
        return 1;
    }
    const int compile_num = ARCHIVE_VERSION_NUMBER;
    const int runtime_num = archive_version_number();
    if (compile_num != runtime_num || archive_version_details() == nullptr) {
        return 1;
    }
    if (std::strcmp(ARCX_DEP_TEST_MODE, "PORTABLE") == 0) {
        if (compile_num != 3008011 ||
            archive_zlib_version() == nullptr ||
            archive_libzstd_version() == nullptr ||
            archive_liblzma_version() == nullptr ||
            archive_liblz4_version() == nullptr) {
            return 1;
        }
    }
    std::printf("CPP17_DEP_SMOKE_OK mode=%s ver=%d\n", ARCX_DEP_TEST_MODE, runtime_num);
    return 0;
}
