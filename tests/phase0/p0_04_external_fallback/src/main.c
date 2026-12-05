#include <archive.h>
#include <archive_entry.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * P0-04 (v2): Per-Case Independent Subprocess Harness for External Fallback Verification
 * Usage:
 *   p0_04_external_fallback <case_name>
 * Cases:
 *   native_gzip | native_zstd | native_xz | native_bzip2 | native_lz4
 *   double_lock_lzop | double_lock_lrzip | double_lock_grzip
 *   unguarded_write_lzop | unguarded_write_lrzip | unguarded_write_grzip
 *   unguarded_read_lzop  | unguarded_read_lrzip  | unguarded_read_grzip
 *   builtin_compress | builtin_b64
 *
 * Note: Does NOT ignore SIGPIPE so any unhandled SIGPIPE crash in unguarded fallback is faithfully observed.
 */

static const char *ret_str(int r) {
    switch (r) {
        case ARCHIVE_OK: return "ARCHIVE_OK";
        case ARCHIVE_EOF: return "ARCHIVE_EOF";
        case ARCHIVE_RETRY: return "ARCHIVE_RETRY";
        case ARCHIVE_WARN: return "ARCHIVE_WARN";
        case ARCHIVE_FAILED: return "ARCHIVE_FAILED";
        case ARCHIVE_FATAL: return "ARCHIVE_FATAL";
        default: return "UNKNOWN";
    }
}

static int run_native_roundtrip(const char *name, const char *ver_str,
                                int (*add_write)(struct archive *),
                                int (*sup_read)(struct archive *)) {
    if (ver_str == NULL) {
        printf("GUARD_BLOCKED %s: native version probe is NULL\n", name);
        return 0;
    }

    uint8_t buf[65536];
    size_t used = 0;

    struct archive *aw = archive_write_new();
    archive_write_set_format_pax_restricted(aw);
    int r_add = add_write(aw);
    /* Double-lock guard: require ARCHIVE_OK strictly; treat ARCHIVE_WARN (external fallback) as reject */
    if (r_add != ARCHIVE_OK) {
        printf("GUARD_ABORT_WRITE %s: add=%s msg=%s\n", name, ret_str(r_add),
               archive_error_string(aw) ? archive_error_string(aw) : "none");
        archive_write_free(aw);
        return 1;
    }

    int ro = archive_write_open_memory(aw, buf, sizeof(buf), &used);
    if (ro != ARCHIVE_OK) {
        printf("FAIL_WRITE_OPEN %s: %s\n", name, ret_str(ro));
        archive_write_free(aw);
        return 1;
    }
    struct archive_entry *e = archive_entry_new();
    archive_entry_set_pathname(e, "canary_test.txt");
    archive_entry_set_size(e, 19);
    archive_entry_set_filetype(e, AE_IFREG);
    archive_entry_set_perm(e, 0644);
    int rh = archive_write_header(aw, e);
    archive_entry_free(e);
    la_ssize_t wd = (rh == ARCHIVE_OK) ? archive_write_data(aw, "arcx fallback probe", 19) : -1;
    int rc = archive_write_close(aw);
    archive_write_free(aw);
    if (rh != ARCHIVE_OK || wd != 19 || rc != ARCHIVE_OK) {
        printf("FAIL_WRITE %s: hdr=%s wd=%zd close=%s\n", name, ret_str(rh), wd, ret_str(rc));
        return 1;
    }

    if (sup_read != NULL) {
        struct archive *ar = archive_read_new();
        archive_read_support_format_tar(ar);
        int rs = sup_read(ar);
        if (rs != ARCHIVE_OK) {
            printf("GUARD_ABORT_READ %s: sup=%s msg=%s\n", name, ret_str(rs),
                   archive_error_string(ar) ? archive_error_string(ar) : "none");
            archive_read_free(ar);
            return 1;
        }
        int ropen = archive_read_open_memory(ar, buf, used);
        struct archive_entry *re = NULL;
        int rhdr = (ropen == ARCHIVE_OK) ? archive_read_next_header(ar, &re) : ropen;
        char tmp[64] = {0};
        la_ssize_t rd = (rhdr == ARCHIVE_OK) ? archive_read_data(ar, tmp, sizeof(tmp) - 1) : -1;
        archive_read_free(ar);
        if (ropen != ARCHIVE_OK || rhdr != ARCHIVE_OK || rd != 19 ||
            memcmp(tmp, "arcx fallback probe", 19) != 0) {
            printf("FAIL_READ %s: open=%s hdr=%s rd=%zd\n", name, ret_str(ropen), ret_str(rhdr), rd);
            return 1;
        }
    }

    printf("PASS_NATIVE %s (ver=%s, archive_bytes=%zu)\n", name, ver_str, used);
    return 0;
}

static int run_double_lock_unlinked(const char *name, const char *ver_str,
                                    int (*add_write)(struct archive *),
                                    int (*sup_read)(struct archive *)) {
    if (ver_str != NULL) {
        printf("UNEXPECTED_NATIVE %s: ver=%s\n", name, ver_str);
        return 1;
    }
    /* Test Lock 2 directly even if Lock 1 were bypassed: register and abort immediately on ARCHIVE_WARN */
    struct archive *aw = archive_write_new();
    archive_write_set_format_pax_restricted(aw);
    int rw = add_write(aw);
    const char *wmsg = archive_error_string(aw);
    printf("LOCK2_WRITE %s: ret=%s msg=%s -> freeing without open()\n",
           name, ret_str(rw), wmsg ? wmsg : "none");
    archive_write_free(aw);

    struct archive *ar = archive_read_new();
    archive_read_support_format_tar(ar);
    int rr = sup_read(ar);
    const char *rmsg = archive_error_string(ar);
    printf("LOCK2_READ  %s: ret=%s msg=%s -> freeing without open()\n",
           name, ret_str(rr), rmsg ? rmsg : "none");
    archive_read_free(ar);

    return (rw != ARCHIVE_OK && rr != ARCHIVE_OK) ? 0 : 1;
}

static int run_unguarded_write(const char *name, int (*add_write)(struct archive *)) {
    uint8_t buf[65536];
    size_t used = 0;
    struct archive *aw = archive_write_new();
    archive_write_set_format_pax_restricted(aw);
    int ra = add_write(aw);
    const char *aerr = archive_error_string(aw);
    int ro = archive_write_open_memory(aw, buf, sizeof(buf), &used);
    struct archive_entry *e = archive_entry_new();
    archive_entry_set_pathname(e, "canary_test.txt");
    archive_entry_set_size(e, 19);
    archive_entry_set_filetype(e, AE_IFREG);
    archive_entry_set_perm(e, 0644);
    int rh = (ro >= ARCHIVE_WARN) ? archive_write_header(aw, e) : ro;
    archive_entry_free(e);
    la_ssize_t wd = (rh >= ARCHIVE_WARN) ? archive_write_data(aw, "arcx fallback probe", 19) : -1;
    int rc = archive_write_close(aw);
    printf("UNGUARDED_WRITE %s: add=%s(%s) open=%s hdr=%s wd=%zd close=%s bytes=%zu err=%s\n",
           name, ret_str(ra), aerr ? aerr : "none", ret_str(ro), ret_str(rh), wd, ret_str(rc),
           used, archive_error_string(aw) ? archive_error_string(aw) : "none");
    archive_write_free(aw);
    return 0;
}

static int run_unguarded_read(const char *name, int (*sup_read)(struct archive *),
                              const unsigned char *magic, size_t magic_len) {
    struct archive *ar = archive_read_new();
    archive_read_support_format_tar(ar);
    int rs = sup_read(ar);
    const char *serr = archive_error_string(ar);
    int ro = archive_read_open_memory(ar, magic, magic_len);
    printf("UNGUARDED_READ %s: sup=%s(%s) open=%s err=%s\n",
           name, ret_str(rs), serr ? serr : "none", ret_str(ro),
           archive_error_string(ar) ? archive_error_string(ar) : "none");
    archive_read_free(ar);
    return 0;
}

int main(int argc, char **argv) {
    if (argc != 2) {
        fprintf(stderr, "Usage: %s <case_name>\n", argv[0]);
        return 2;
    }
    const char *c = argv[1];

    if (strcmp(c, "native_gzip") == 0)
        return run_native_roundtrip("gzip", archive_zlib_version(), archive_write_add_filter_gzip, archive_read_support_filter_gzip);
    if (strcmp(c, "native_zstd") == 0)
        return run_native_roundtrip("zstd", archive_libzstd_version(), archive_write_add_filter_zstd, archive_read_support_filter_zstd);
    if (strcmp(c, "native_xz") == 0)
        return run_native_roundtrip("xz", archive_liblzma_version(), archive_write_add_filter_xz, archive_read_support_filter_xz);
    if (strcmp(c, "native_bzip2") == 0)
        return run_native_roundtrip("bzip2", archive_bzlib_version(), archive_write_add_filter_bzip2, archive_read_support_filter_bzip2);
    if (strcmp(c, "native_lz4") == 0)
        return run_native_roundtrip("lz4", archive_liblz4_version(), archive_write_add_filter_lz4, archive_read_support_filter_lz4);

    if (strcmp(c, "double_lock_lzop") == 0)
        return run_double_lock_unlinked("lzop", archive_liblzo2_version(), archive_write_add_filter_lzop, archive_read_support_filter_lzop);
    if (strcmp(c, "double_lock_lrzip") == 0)
        return run_double_lock_unlinked("lrzip", NULL, archive_write_add_filter_lrzip, archive_read_support_filter_lrzip);
    if (strcmp(c, "double_lock_grzip") == 0)
        return run_double_lock_unlinked("grzip", NULL, archive_write_add_filter_grzip, archive_read_support_filter_grzip);

    if (strcmp(c, "unguarded_write_lzop") == 0)
        return run_unguarded_write("lzop", archive_write_add_filter_lzop);
    if (strcmp(c, "unguarded_write_lrzip") == 0)
        return run_unguarded_write("lrzip", archive_write_add_filter_lrzip);
    if (strcmp(c, "unguarded_write_grzip") == 0)
        return run_unguarded_write("grzip", archive_write_add_filter_grzip);

    if (strcmp(c, "unguarded_read_lzop") == 0) {
        const unsigned char m[] = {0x89, 'L', 'Z', 'O', 0x00, 0x0d, 0x0a, 0x1a, 0x0a};
        return run_unguarded_read("lzop", archive_read_support_filter_lzop, m, sizeof(m));
    }
    if (strcmp(c, "unguarded_read_lrzip") == 0) {
        const unsigned char m[] = {'L', 'R', 'Z', 'I', 0x00, 0x06, 0x00, 0x00};
        return run_unguarded_read("lrzip", archive_read_support_filter_lrzip, m, sizeof(m));
    }
    if (strcmp(c, "unguarded_read_grzip") == 0) {
        const unsigned char m[] = {'G', 'R', 'Z', 'i', 'p', 'I', 'I', 0x00, 0x02, 0x04, ':', ')'};
        return run_unguarded_read("grzip", archive_read_support_filter_grzip, m, sizeof(m));
    }

    if (strcmp(c, "builtin_compress") == 0)
        return run_native_roundtrip("compress", "builtin", archive_write_add_filter_compress, archive_read_support_filter_compress);
    if (strcmp(c, "builtin_b64") == 0)
        return run_native_roundtrip("b64encode", "builtin", archive_write_add_filter_b64encode, NULL);

    fprintf(stderr, "Unknown case: %s\n", c);
    return 2;
}
