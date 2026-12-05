#include <archive.h>
#include <archive_entry.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * P0-05: libarchive 3.8.11 ZIP Compression & Encryption Matrix Probe
 * - Modes:
 *   --write-matrix <out_dir> : tests store/deflate/zstd/lzma/xz x none/zipcrypt/aes128/aes256
 *   --inspect <zip_path> <mode: none|wrong|good|cb_good> [passphrase]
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

typedef struct cb_pass_ctx {
    const char *pass;
    int calls;
} cb_pass_ctx_t;

static const char *pass_cb(struct archive *a, void *client_data) {
    (void)a;
    cb_pass_ctx_t *ctx = (cb_pass_ctx_t *)client_data;
    ctx->calls++;
    if (ctx->calls > 2) return NULL;
    return ctx->pass;
}

static const char *TEST_DATA = "ARCX-P0-05-SECRET-PAYLOAD-0123456789ABCDEF-REPEAT-REPEAT-REPEAT\n";

static int write_zip_case(const char *out_path, const char *comp, const char *enc,
                          const char *pass, char *diag, size_t diag_cap) {
    struct archive *a = archive_write_new();
    int rf = archive_write_set_format_zip(a);
    int rc = ARCHIVE_OK, re = ARCHIVE_OK, rp = ARCHIVE_OK;
    if (rf == ARCHIVE_OK && comp != NULL) {
        rc = archive_write_set_format_option(a, "zip", "compression", comp);
    }
    if (rf == ARCHIVE_OK && rc == ARCHIVE_OK && enc != NULL) {
        re = archive_write_set_format_option(a, "zip", "encryption", enc);
    }
    if (rf == ARCHIVE_OK && rc == ARCHIVE_OK && re == ARCHIVE_OK && pass != NULL) {
        rp = archive_write_set_passphrase(a, pass);
    }
    if (rf != ARCHIVE_OK || rc != ARCHIVE_OK || re != ARCHIVE_OK || rp != ARCHIVE_OK) {
        snprintf(diag, diag_cap, "opt_err(fmt=%s comp=%s enc=%s pass=%s errno=%d msg=%s)",
                 ret_str(rf), ret_str(rc), ret_str(re), ret_str(rp),
                 archive_errno(a), archive_error_string(a) ? archive_error_string(a) : "none");
        archive_write_free(a);
        return -1;
    }

    int ro = archive_write_open_filename(a, out_path);
    if (ro != ARCHIVE_OK) {
        snprintf(diag, diag_cap, "open=%s errno=%d msg=%s", ret_str(ro),
                 archive_errno(a), archive_error_string(a) ? archive_error_string(a) : "none");
        archive_write_free(a);
        return -1;
    }

    struct archive_entry *e = archive_entry_new();
    archive_entry_set_pathname_utf8(e, "secret.txt");
    archive_entry_set_size(e, (la_int64_t)strlen(TEST_DATA));
    archive_entry_set_filetype(e, AE_IFREG);
    archive_entry_set_perm(e, 0644);

    int rh = archive_write_header(a, e);
    archive_entry_free(e);
    if (rh != ARCHIVE_OK) {
        snprintf(diag, diag_cap, "hdr=%s errno=%d msg=%s", ret_str(rh),
                 archive_errno(a), archive_error_string(a) ? archive_error_string(a) : "none");
        archive_write_free(a);
        return -1;
    }

    la_ssize_t wd = archive_write_data(a, TEST_DATA, strlen(TEST_DATA));
    int rclose = archive_write_close(a);
    if (wd != (la_ssize_t)strlen(TEST_DATA) || rclose != ARCHIVE_OK) {
        snprintf(diag, diag_cap, "data=%zd close=%s errno=%d msg=%s", wd, ret_str(rclose),
                 archive_errno(a), archive_error_string(a) ? archive_error_string(a) : "none");
        archive_write_free(a);
        return -1;
    }
    archive_write_free(a);
    snprintf(diag, diag_cap, "ARCHIVE_OK");
    return 0;
}

static int inspect_zip_file(const char *path, const char *mode, const char *pass,
                            int use_streamable) {
    struct archive *a = archive_read_new();
    int rf = use_streamable ? archive_read_support_format_zip_streamable(a)
                            : archive_read_support_format_zip(a);
    if (rf != ARCHIVE_OK) {
        printf("  [%s] set_fmt=%s msg=%s\n", mode, ret_str(rf),
               archive_error_string(a) ? archive_error_string(a) : "none");
        archive_read_free(a);
        return 1;
    }

    cb_pass_ctx_t cb_ctx = {pass, 0};
    if (strcmp(mode, "wrong") == 0 || strcmp(mode, "good") == 0) {
        archive_read_add_passphrase(a, pass);
    } else if (strcmp(mode, "cb_good") == 0) {
        archive_read_set_passphrase_callback(a, &cb_ctx, pass_cb);
    }

    int ro = archive_read_open_filename(a, path, 16384);
    if (ro != ARCHIVE_OK) {
        printf("  [%s] open=%s errno=%d msg=%s\n", mode, ret_str(ro),
               archive_errno(a), archive_error_string(a) ? archive_error_string(a) : "none");
        archive_read_free(a);
        return 1;
    }

    int has_enc_pre = archive_read_has_encrypted_entries(a);
    int caps_pre = archive_read_format_capabilities(a);

    struct archive_entry *e = NULL;
    int rh = archive_read_next_header(a, &e);
    int has_enc_post = archive_read_has_encrypted_entries(a);
    int caps_post = archive_read_format_capabilities(a);
    int data_enc = (rh == ARCHIVE_OK) ? archive_entry_is_data_encrypted(e) : -99;
    int meta_enc = (rh == ARCHIVE_OK) ? archive_entry_is_metadata_encrypted(e) : -99;

    const void *blk = NULL;
    size_t bsz = 0;
    la_int64_t off = 0;
    int rd = ARCHIVE_OK;
    char out_buf[512] = {0};
    size_t out_len = 0;
    if (rh == ARCHIVE_OK) {
        while ((rd = archive_read_data_block(a, &blk, &bsz, &off)) == ARCHIVE_OK) {
            if (bsz > 0 && out_len + bsz < sizeof(out_buf)) {
                memcpy(out_buf + out_len, blk, bsz);
                out_len += bsz;
            }
        }
    }

    int match = (rd == ARCHIVE_EOF && out_len == strlen(TEST_DATA) &&
                 memcmp(out_buf, TEST_DATA, out_len) == 0);

    printf("  [%-7s %s] pre_enc=%d post_enc=%d caps=(0x%x->0x%x) data_enc=%d meta_enc=%d | hdr=%s data_blk=%s errno=%d msg=\"%s\" | bytes=%zu match=%s cb_calls=%d\n",
           mode, use_streamable ? "stream" : "seek  ",
           has_enc_pre, has_enc_post, caps_pre, caps_post, data_enc, meta_enc,
           ret_str(rh), ret_str(rd), archive_errno(a),
           archive_error_string(a) ? archive_error_string(a) : "none",
           out_len, match ? "YES" : "NO", cb_ctx.calls);

    archive_read_free(a);
    return match ? 0 : 1;
}

int main(int argc, char **argv) {
    if (argc == 3 && strcmp(argv[1], "--write-matrix") == 0) {
        const char *out_dir = argv[2];
        const char *comps[] = {"store", "deflate", "zstd", "lzma", "xz"};
        const char *encs[] = {NULL, "zipcrypt", "aes128", "aes256"};
        const char *pass = "ArcxTestPass#2026";

        printf("=== P0-05: libarchive %s ZIP Write & Self-Read Matrix ===\n",
               archive_version_string());
        for (size_t ci = 0; ci < sizeof(comps) / sizeof(comps[0]); ci++) {
            for (size_t ei = 0; ei < sizeof(encs) / sizeof(encs[0]); ei++) {
                const char *ename = encs[ei] ? encs[ei] : "none";
                char path[512];
                snprintf(path, sizeof(path), "%s/la_%s_%s.zip", out_dir, comps[ci], ename);
                char diag[256];
                int wr = write_zip_case(path, comps[ci], encs[ei],
                                        encs[ei] ? pass : NULL, diag, sizeof(diag));
                printf("[comp=%-7s enc=%-8s] WRITE: %s -> %s\n",
                       comps[ci], ename, wr == 0 ? "PASS" : "FAIL", diag);
                if (wr == 0) {
                    if (encs[ei] == NULL) {
                        inspect_zip_file(path, "none", NULL, 0);
                    } else {
                        inspect_zip_file(path, "none", NULL, 0);
                        inspect_zip_file(path, "wrong", "WrongPass999", 0);
                        inspect_zip_file(path, "good", pass, 0);
                        inspect_zip_file(path, "cb_good", pass, 0);
                        inspect_zip_file(path, "good", pass, 1);
                    }
                }
            }
        }
        return 0;
    }

    if (argc >= 4 && strcmp(argv[1], "--inspect") == 0) {
        const char *path = argv[2];
        const char *pass = argv[3];
        printf("[external_inspect: %s]\n", path);
        inspect_zip_file(path, "none", NULL, 0);
        inspect_zip_file(path, "wrong", "WrongPass999", 0);
        inspect_zip_file(path, "good", pass, 0);
        inspect_zip_file(path, "cb_good", pass, 0);
        inspect_zip_file(path, "none", NULL, 1);
        inspect_zip_file(path, "good", pass, 1);
        return 0;
    }

    fprintf(stderr, "Usage: %s --write-matrix <out_dir> | --inspect <zip_path> <passphrase>\n", argv[0]);
    return 2;
}
