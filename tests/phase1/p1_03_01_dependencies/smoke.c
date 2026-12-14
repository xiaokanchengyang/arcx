/*
 * P1-03-01 Dependency Integration Smoke Test (C11).
 * Verifies version headers, runtime linkage, codec version symbol availability,
 * public header purity (arcx.h independent of archive.h), and C2-03 bytes_per_block=0
 * archive_write_open() portability behavior across toolchains.
 *
 * Strictly contains NO Backend Manager, L1-L4 capability logic, compression, or extraction.
 */
#include "arcx/arcx.h"
#include <archive.h>

#include <stdio.h>
#include <string.h>

static int noop_open(struct archive *a, void *client_data)
{
    (void)a;
    (void)client_data;
    return ARCHIVE_OK;
}

static la_ssize_t noop_write(struct archive *a, void *client_data, const void *buff, size_t n)
{
    (void)a;
    (void)client_data;
    (void)buff;
    return (la_ssize_t)n;
}

static int noop_close(struct archive *a, void *client_data)
{
    (void)a;
    (void)client_data;
    return ARCHIVE_OK;
}

int main(void)
{
    int compile_num = ARCHIVE_VERSION_NUMBER;
    int runtime_num = archive_version_number();
    const char *ver_str = archive_version_string();
    const char *details = archive_version_details();
    const char *zlib_v = archive_zlib_version();
    const char *zstd_v = archive_libzstd_version();
    const char *lzma_v = archive_liblzma_version();
    const char *lz4_v = archive_liblz4_version();
    const char *bz2_v = archive_bzlib_version();
    const char *ossl_v = archive_openssl_version();
    const char *cng_v = archive_cng_version();
    const char *lzo_v = archive_liblzo2_version();

    if (arcx_abi_is_frozen() != 0) {
        fprintf(stderr, "FAIL: ARCX ABI must remain unfrozen (0)\n");
        return 1;
    }

    printf("ARCX_DEP_TEST_MODE=%s\n", ARCX_DEP_TEST_MODE);
    printf("compile_ARCHIVE_VERSION_NUMBER=%d\n", compile_num);
    printf("runtime_archive_version_number=%d\n", runtime_num);
    printf("archive_version_string=%s\n", ver_str ? ver_str : "(null)");
    printf("archive_version_details=%s\n", details ? details : "(null)");
    printf("codec_zlib=%s\n", zlib_v ? zlib_v : "(null)");
    printf("codec_zstd=%s\n", zstd_v ? zstd_v : "(null)");
    printf("codec_liblzma=%s\n", lzma_v ? lzma_v : "(null)");
    printf("codec_liblz4=%s\n", lz4_v ? lz4_v : "(null)");
    printf("codec_bzlib=%s\n", bz2_v ? bz2_v : "(null)");
    printf("crypto_openssl=%s\n", ossl_v ? ossl_v : "(null)");
    printf("crypto_cng=%s\n", cng_v ? cng_v : "(null)");
    printf("codec_lzo2=%s\n", lzo_v ? lzo_v : "(null)");

    if (runtime_num != compile_num || ver_str == NULL || details == NULL) {
        fprintf(stderr, "FAIL: Runtime libarchive version (%d) != compile header (%d)\n",
                runtime_num, compile_num);
        return 1;
    }

    if (strcmp(ARCX_DEP_TEST_MODE, "PORTABLE") == 0) {
        if (compile_num != 3008011 || runtime_num != 3008011) {
            fprintf(stderr, "FAIL: Expected locked 3008011 in PORTABLE mode\n");
            return 1;
        }
        if (zlib_v == NULL || zstd_v == NULL || lzma_v == NULL || lz4_v == NULL) {
            fprintf(stderr, "FAIL: Missing required PORTABLE codec version symbol\n");
            return 1;
        }
        if (ARCX_DEP_EXPECT_BZIP2 && bz2_v == NULL) {
            fprintf(stderr, "FAIL: ARCX_LIBARCHIVE_HAS_BZIP2=1 but archive_bzlib_version()==NULL\n");
            return 1;
        }
        if (!ARCX_DEP_EXPECT_BZIP2 && bz2_v != NULL) {
            fprintf(stderr, "FAIL: BZip2 disabled but archive_bzlib_version()!=NULL\n");
            return 1;
        }
        if (ossl_v != NULL || lzo_v != NULL) {
            fprintf(stderr, "FAIL: Unexpected OpenSSL/LZO symbol in PORTABLE mode\n");
            return 1;
        }
#if defined(_WIN32)
        if (cng_v == NULL) {
            fprintf(stderr, "FAIL: Expected Windows CNG enabled in PORTABLE mode\n");
            return 1;
        }
#endif
    }

    /*
     * C2-03 Portability Check (R1-02 Strict Fail-Closed):
     * archive_write_set_bytes_per_block(aw, 0) causes archive_write_client_open()
     * to call malloc(0). Verify every step (new, set_bytes_per_block, open,
     * close, free) succeeds with ARCHIVE_OK; fail loudly otherwise.
     */
    struct archive *aw = archive_write_new();
    if (aw == NULL) {
        fprintf(stderr, "FAIL: archive_write_new() returned NULL\n");
        return 1;
    }

    int r_bpb = archive_write_set_bytes_per_block(aw, 0);
    if (r_bpb != ARCHIVE_OK) {
        const char *err = archive_error_string(aw);
        fprintf(stderr, "FAIL: archive_write_set_bytes_per_block(aw, 0) rc=%d err=%s\n",
                r_bpb, err ? err : "(null)");
        (void)archive_write_free(aw);
        return 1;
    }

    int dummy = 0;
    int r_open = archive_write_open(aw, &dummy, noop_open, noop_write, noop_close);
    if (r_open != ARCHIVE_OK) {
        const char *err = archive_error_string(aw);
        fprintf(stderr, "FAIL: archive_write_open(bytes_per_block=0) rc=%d err=%s\n",
                r_open, err ? err : "(null)");
        (void)archive_write_close(aw);
        (void)archive_write_free(aw);
        return 1;
    }

    int r_close = archive_write_close(aw);
    if (r_close != ARCHIVE_OK) {
        const char *err = archive_error_string(aw);
        fprintf(stderr, "FAIL: archive_write_close(bytes_per_block=0) rc=%d err=%s\n",
                r_close, err ? err : "(null)");
        (void)archive_write_free(aw);
        return 1;
    }

    int r_free = archive_write_free(aw);
    if (r_free != ARCHIVE_OK) {
        fprintf(stderr, "FAIL: archive_write_free(bytes_per_block=0) rc=%d\n", r_free);
        return 1;
    }

    printf("C2_03_bytes_per_block_0 set=%d open=%d close=%d free=%d err=none\n",
           r_bpb, r_open, r_close, r_free);
    printf("C2_03_BYTES_PER_BLOCK_ZERO=PASS\n");
    return 0;
}
