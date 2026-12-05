#include <archive.h>
#include <stdio.h>

static const char *null_to_missing(const char *s) {
    return s != NULL ? s : "(none/not linked)";
}

int main(void) {
    printf("Compiler C Standard (__STDC_VERSION__): %ldL\n", (long)__STDC_VERSION__);
    printf("libarchive header version : %s (%d)\n",
           ARCHIVE_VERSION_STRING, ARCHIVE_VERSION_NUMBER);
    printf("libarchive runtime version: %s (%d)\n",
           null_to_missing(archive_version_string()),
           archive_version_number());
    printf("libarchive details        : %s\n",
           null_to_missing(archive_version_details()));
    printf("  zlib     : %s\n", null_to_missing(archive_zlib_version()));
    printf("  libzstd  : %s\n", null_to_missing(archive_libzstd_version()));
    printf("  liblzma  : %s\n", null_to_missing(archive_liblzma_version()));
    printf("  bzlib    : %s\n", null_to_missing(archive_bzlib_version()));
    printf("  liblz4   : %s\n", null_to_missing(archive_liblz4_version()));
    printf("  liblzo2  : %s\n", null_to_missing(archive_liblzo2_version()));
    printf("  openssl  : %s\n", null_to_missing(archive_openssl_version()));
    printf("  libxml2  : %s\n", null_to_missing(archive_libxml2_version()));
    printf("  libacl   : %s\n", null_to_missing(archive_libacl_version()));
    return 0;
}
