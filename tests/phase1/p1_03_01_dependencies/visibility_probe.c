#include "arcx/arcx.h"
#include <archive.h>

int arcx_p1_03_01_visibility_probe_internal(void);

int arcx_p1_03_01_visibility_probe_internal(void)
{
    int sum = archive_version_number() + (int)arcx_abi_is_frozen();
    struct archive *a = archive_write_new();
    if (a != NULL) {
        sum += (archive_write_add_filter_gzip(a) == ARCHIVE_OK) ? 1 : 0;
        sum += (archive_write_add_filter_zstd(a) == ARCHIVE_OK) ? 1 : 0;
        sum += (archive_write_add_filter_xz(a) == ARCHIVE_OK) ? 1 : 0;
        sum += (archive_write_add_filter_lz4(a) == ARCHIVE_OK) ? 1 : 0;
        sum += (archive_write_add_filter_bzip2(a) == ARCHIVE_OK) ? 1 : 0;
        (void)archive_write_free(a);
    }
    return sum;
}
