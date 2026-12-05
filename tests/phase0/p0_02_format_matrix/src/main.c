#include <archive.h>
#include <archive_entry.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/*
 * P0-02: libarchive 3.8.11 Core Format Capability Matrix Probe
 * - Formats tested: TAR (gnutar, ustar), PAX (pax, pax_restricted), ZIP (default/deflate, store, zstd), 7Z
 * - Modes:
 *   1. Seekable memory buffer write -> independent explicit-format read verification
 *   2. Non-seekable stream callback write (write/close only, no seek) -> independent read verification
 *   3. Payloads: multi-file, 0-byte empty file, long path (>260 chars nested)
 *   4. Disk archive generation for external CLI cross-verification (tar, unzip, 7z)
 *   5. L4 micro-probe latency measurement
 * - STRICT RULE: NEVER call archive_read_support_format_all().
 */

typedef struct mem_buf {
    uint8_t *data;
    size_t size;
    size_t cap;
    size_t read_pos;
    bool seekable;
} mem_buf_t;

typedef struct payload_item {
    const char *path;
    const uint8_t *data;
    size_t size;
} payload_item_t;

static double now_ms(void) {
    struct timespec ts;
    timespec_get(&ts, TIME_UTC);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

static int mem_open_cb(struct archive *a, void *client_data) {
    (void)a;
    (void)client_data;
    return ARCHIVE_OK;
}

static la_ssize_t mem_write_cb(struct archive *a, void *client_data,
                               const void *buff, size_t length) {
    (void)a;
    mem_buf_t *mb = (mem_buf_t *)client_data;
    if (length == 0) return 0;
    if (mb->size + length > mb->cap) {
        size_t new_cap = mb->cap == 0 ? 4096 : mb->cap * 2;
        while (new_cap < mb->size + length) new_cap *= 2;
        uint8_t *p = realloc(mb->data, new_cap);
        if (!p) {
            errno = ENOMEM;
            return -1;
        }
        mb->data = p;
        mb->cap = new_cap;
    }
    memcpy(mb->data + mb->size, buff, length);
    mb->size += length;
    return (la_ssize_t)length;
}

static int mem_close_cb(struct archive *a, void *client_data) {
    (void)a;
    (void)client_data;
    return ARCHIVE_OK;
}

static la_ssize_t mem_read_cb(struct archive *a, void *client_data, const void **buff) {
    (void)a;
    mem_buf_t *mb = (mem_buf_t *)client_data;
    if (mb->read_pos >= mb->size) {
        *buff = NULL;
        return 0;
    }
    size_t avail = mb->size - mb->read_pos;
    size_t chunk = avail > 8192 ? 8192 : avail;
    *buff = mb->data + mb->read_pos;
    mb->read_pos += chunk;
    return (la_ssize_t)chunk;
}

static la_int64_t mem_seek_cb(struct archive *a, void *client_data, la_int64_t offset, int whence) {
    (void)a;
    mem_buf_t *mb = (mem_buf_t *)client_data;
    if (!mb->seekable) {
        return ARCHIVE_FAILED;
    }
    la_int64_t new_pos = 0;
    if (whence == SEEK_SET) new_pos = offset;
    else if (whence == SEEK_CUR) new_pos = (la_int64_t)mb->read_pos + offset;
    else if (whence == SEEK_END) new_pos = (la_int64_t)mb->size + offset;
    else return ARCHIVE_FAILED;

    if (new_pos < 0 || (size_t)new_pos > mb->size) return ARCHIVE_FAILED;
    mb->read_pos = (size_t)new_pos;
    return new_pos;
}

typedef struct fmt_spec {
    const char *label;
    int (*set_write_fmt)(struct archive *);
    int (*set_write_opt)(struct archive *);
    int (*set_read_fmt)(struct archive *);
    int (*set_read_fmt_stream)(struct archive *); /* optional non-seekable reader */
    const char *disk_ext;
} fmt_spec_t;

static int set_zip_deflate(struct archive *a) {
    return archive_write_zip_set_compression_deflate(a);
}
static int set_zip_store(struct archive *a) {
    return archive_write_zip_set_compression_store(a);
}
static int set_zip_zstd(struct archive *a) {
    return archive_write_zip_set_compression_zstd(a);
}

static const char *ret_str(int r) {
    switch (r) {
        case ARCHIVE_OK: return "ARCHIVE_OK";
        case ARCHIVE_EOF: return "ARCHIVE_EOF";
        case ARCHIVE_RETRY: return "ARCHIVE_RETRY";
        case ARCHIVE_WARN: return "ARCHIVE_WARN";
        case ARCHIVE_FAILED: return "ARCHIVE_FAILED";
        case ARCHIVE_FATAL: return "ARCHIVE_FATAL";
        default: return "UNKNOWN_RET";
    }
}

static int verify_read_buffer(const fmt_spec_t *spec, const mem_buf_t *src, bool seekable_read,
                              const payload_item_t *items, size_t n_items,
                              char *err_buf, size_t err_cap) {
    struct archive *a = archive_read_new();
    if (!a) {
        snprintf(err_buf, err_cap, "archive_read_new failed");
        return -1;
    }
    int r = ARCHIVE_OK;
    /* Explicitly register ONLY the target format (NEVER archive_read_support_format_all) */
    if (!seekable_read && spec->set_read_fmt_stream != NULL) {
        r = spec->set_read_fmt_stream(a);
    } else {
        r = spec->set_read_fmt(a);
    }
    if (r < ARCHIVE_WARN) {
        snprintf(err_buf, err_cap, "set_read_fmt=%s (%s)", ret_str(r),
                 archive_error_string(a) ? archive_error_string(a) : "none");
        archive_read_free(a);
        return -1;
    }

    mem_buf_t reader_mb = *src;
    reader_mb.read_pos = 0;
    reader_mb.seekable = seekable_read;

    if (seekable_read) {
        r = archive_read_open_memory(a, reader_mb.data, reader_mb.size);
    } else {
        archive_read_set_callback_data(a, &reader_mb);
        archive_read_set_read_callback(a, mem_read_cb);
        /* Do NOT set seek callback to simulate non-seekable pipe/stdin */
        r = archive_read_open1(a);
    }
    if (r != ARCHIVE_OK) {
        snprintf(err_buf, err_cap, "open=%s errno=%d msg=%s", ret_str(r), archive_errno(a),
                 archive_error_string(a) ? archive_error_string(a) : "none");
        archive_read_free(a);
        return -1;
    }

    bool matched[8] = {false};
    size_t seen = 0;
    struct archive_entry *entry = NULL;
    while ((r = archive_read_next_header(a, &entry)) == ARCHIVE_OK) {
        const char *pathname = archive_entry_pathname_utf8(entry);
        if (!pathname) pathname = archive_entry_pathname(entry);
        la_int64_t declared = archive_entry_size(entry);
        int size_is_set = archive_entry_size_is_set(entry);

        int idx = -1;
        for (size_t i = 0; i < n_items; i++) {
            if (pathname && strcmp(pathname, items[i].path) == 0) {
                idx = (int)i;
                break;
            }
        }
        if (idx < 0) {
            snprintf(err_buf, err_cap, "unexpected/mangled path='%s'", pathname ? pathname : "(null)");
            archive_read_free(a);
            return -1;
        }
        if (size_is_set && (size_t)declared != items[idx].size) {
            snprintf(err_buf, err_cap, "size mismatch for '%s': got=%lld expected=%zu",
                     pathname, (long long)declared, items[idx].size);
            archive_read_free(a);
            return -1;
        }
        if (!size_is_set && !seekable_read) {
            /* Streamable ZIP with Data Descriptor: header omits size until EOF of entry */
        } else if (!size_is_set && seekable_read) {
            snprintf(err_buf, err_cap, "size unset on seekable read for '%s'", pathname);
            archive_read_free(a);
            return -1;
        }

        uint8_t *buf = items[idx].size > 0 ? malloc(items[idx].size) : NULL;
        size_t total = 0;
        const void *blk = NULL;
        size_t blk_sz = 0;
        la_int64_t offset = 0;
        int dr;
        while ((dr = archive_read_data_block(a, &blk, &blk_sz, &offset)) == ARCHIVE_OK) {
            if (blk_sz > 0) {
                if (!buf || (size_t)offset + blk_sz > items[idx].size) {
                    snprintf(err_buf, err_cap, "overflow on '%s'", pathname);
                    free(buf);
                    archive_read_free(a);
                    return -1;
                }
                memcpy(buf + (size_t)offset, blk, blk_sz);
                total += blk_sz;
            }
        }
        if (dr != ARCHIVE_EOF) {
            snprintf(err_buf, err_cap, "read_data_block=%s errno=%d msg=%s", ret_str(dr),
                     archive_errno(a), archive_error_string(a) ? archive_error_string(a) : "none");
            free(buf);
            archive_read_free(a);
            return -1;
        }
        if (total != items[idx].size ||
            (items[idx].size > 0 && memcmp(buf, items[idx].data, items[idx].size) != 0)) {
            snprintf(err_buf, err_cap, "content mismatch on '%s' (total=%zu)", pathname, total);
            free(buf);
            archive_read_free(a);
            return -1;
        }
        free(buf);
        matched[idx] = true;
        seen++;
    }

    if (r != ARCHIVE_EOF) {
        snprintf(err_buf, err_cap, "next_header=%s errno=%d msg=%s", ret_str(r),
                 archive_errno(a), archive_error_string(a) ? archive_error_string(a) : "none");
        archive_read_free(a);
        return -1;
    }

    archive_read_free(a);
    if (seen != n_items) {
        snprintf(err_buf, err_cap, "entry count mismatch: got=%zu expected=%zu", seen, n_items);
        return -1;
    }
    for (size_t i = 0; i < n_items; i++) {
        if (!matched[i]) {
            snprintf(err_buf, err_cap, "missing entry '%s'", items[i].path);
            return -1;
        }
    }
    snprintf(err_buf, err_cap, "OK (entries=%zu, bytes=%zu)", seen, src->size);
    return 0;
}

static int run_write_test(const fmt_spec_t *spec, bool use_seekable_mem,
                          const payload_item_t *items, size_t n_items,
                          mem_buf_t *out_mb, const char *disk_path,
                          char *write_msg, size_t write_cap) {
    struct archive *a = archive_write_new();
    if (!a) {
        snprintf(write_msg, write_cap, "archive_write_new failed");
        return -1;
    }
    int r = spec->set_write_fmt(a);
    if (r != ARCHIVE_OK) {
        snprintf(write_msg, write_cap, "set_format=%s errno=%d msg=%s", ret_str(r),
                 archive_errno(a), archive_error_string(a) ? archive_error_string(a) : "none");
        archive_write_free(a);
        return -1;
    }
    if (spec->set_write_opt != NULL) {
        r = spec->set_write_opt(a);
        if (r != ARCHIVE_OK) {
            snprintf(write_msg, write_cap, "set_opt=%s errno=%d msg=%s", ret_str(r),
                     archive_errno(a), archive_error_string(a) ? archive_error_string(a) : "none");
            archive_write_free(a);
            return -1;
        }
    }

    memset(out_mb, 0, sizeof(*out_mb));
    if (disk_path != NULL) {
        r = archive_write_open_filename(a, disk_path);
    } else if (use_seekable_mem) {
        /* Use callback with open/write/close (libarchive memory writer or custom) */
        /* Note: open_memory uses fixed buffer; open2 without seek simulates stream */
        out_mb->cap = (size_t)1024u * 1024u;
        out_mb->data = malloc(out_mb->cap);
        r = archive_write_open_memory(a, out_mb->data, out_mb->cap, &out_mb->size);
    } else {
        /* Custom stream write callback (non-seekable pipe simulation) */
        r = archive_write_open(a, out_mb, mem_open_cb, mem_write_cb, mem_close_cb);
    }
    if (r != ARCHIVE_OK) {
        snprintf(write_msg, write_cap, "open=%s errno=%d msg=%s", ret_str(r),
                 archive_errno(a), archive_error_string(a) ? archive_error_string(a) : "none");
        archive_write_free(a);
        return -1;
    }

    for (size_t i = 0; i < n_items; i++) {
        struct archive_entry *entry = archive_entry_new();
        archive_entry_set_pathname_utf8(entry, items[i].path);
        archive_entry_set_size(entry, (la_int64_t)items[i].size);
        archive_entry_set_filetype(entry, AE_IFREG);
        archive_entry_set_perm(entry, 0644);
        archive_entry_set_mtime(entry, 1700000000, 0);

        r = archive_write_header(a, entry);
        if (r != ARCHIVE_OK) {
            snprintf(write_msg, write_cap, "write_header[%s]=%s errno=%d msg=%s",
                     items[i].path, ret_str(r), archive_errno(a),
                     archive_error_string(a) ? archive_error_string(a) : "none");
            archive_entry_free(entry);
            archive_write_free(a);
            return -1;
        }
        if (items[i].size > 0) {
            la_ssize_t w = archive_write_data(a, items[i].data, items[i].size);
            if (w != (la_ssize_t)items[i].size) {
                snprintf(write_msg, write_cap, "write_data[%s]=%zd errno=%d msg=%s",
                         items[i].path, w, archive_errno(a),
                         archive_error_string(a) ? archive_error_string(a) : "none");
                archive_entry_free(entry);
                archive_write_free(a);
                return -1;
            }
        }
        archive_entry_free(entry);
    }

    r = archive_write_close(a);
    if (r != ARCHIVE_OK) {
        snprintf(write_msg, write_cap, "close=%s errno=%d msg=%s", ret_str(r),
                 archive_errno(a), archive_error_string(a) ? archive_error_string(a) : "none");
        archive_write_free(a);
        return -1;
    }
    archive_write_free(a);
    snprintf(write_msg, write_cap, "ARCHIVE_OK (archive_bytes=%zu)", out_mb->size);
    return 0;
}

static void measure_l4_probe_latency(const fmt_spec_t *spec) {
    double t0 = now_ms();
    uint8_t scratch[65536];
    size_t used = 0;
    struct archive *aw = archive_write_new();
    int rw = spec->set_write_fmt(aw);
    if (rw == ARCHIVE_OK && spec->set_write_opt != NULL) {
        rw = spec->set_write_opt(aw);
    }
    if (rw == ARCHIVE_OK) {
        rw = archive_write_open_memory(aw, scratch, sizeof(scratch), &used);
    }
    if (rw == ARCHIVE_OK) {
        struct archive_entry *e = archive_entry_new();
        archive_entry_set_pathname(e, "probe.txt");
        archive_entry_set_size(e, 1);
        archive_entry_set_filetype(e, AE_IFREG);
        archive_entry_set_perm(e, 0644);
        rw = archive_write_header(aw, e);
        if (rw == ARCHIVE_OK) {
            archive_write_data(aw, "x", 1);
        }
        archive_entry_free(e);
        if (rw == ARCHIVE_OK) rw = archive_write_close(aw);
    }
    archive_write_free(aw);

    int rr = ARCHIVE_FATAL;
    if (rw == ARCHIVE_OK && used > 0) {
        struct archive *ar = archive_read_new();
        rr = spec->set_read_fmt(ar);
        if (rr == ARCHIVE_OK) rr = archive_read_open_memory(ar, scratch, used);
        struct archive_entry *re = NULL;
        if (rr == ARCHIVE_OK) rr = archive_read_next_header(ar, &re);
        archive_read_free(ar);
    }
    double t1 = now_ms();
    printf("  L4_PROBE %-18s: write=%s read=%s bytes=%zu latency=%.3f ms\n",
           spec->label, ret_str(rw), ret_str(rr), used, t1 - t0);
}

int main(int argc, char **argv) {
    if (argc == 4 && strcmp(argv[1], "--verify-file") == 0) {
        const char *fmt = argv[2];
        const char *fpath = argv[3];
        struct archive *a = archive_read_new();
        int r = ARCHIVE_FATAL;
        if (strcmp(fmt, "tar") == 0) r = archive_read_support_format_tar(a);
        else if (strcmp(fmt, "zip") == 0) r = archive_read_support_format_zip(a);
        else if (strcmp(fmt, "7zip") == 0) r = archive_read_support_format_7zip(a);
        if (r != ARCHIVE_OK) {
            printf("verify-file %s: set_format=%s (%s)\n", fpath, ret_str(r),
                   archive_error_string(a) ? archive_error_string(a) : "none");
            archive_read_free(a);
            return 1;
        }
        r = archive_read_open_filename(a, fpath, 16384);
        if (r != ARCHIVE_OK) {
            printf("verify-file %s: open=%s (%s)\n", fpath, ret_str(r),
                   archive_error_string(a) ? archive_error_string(a) : "none");
            archive_read_free(a);
            return 1;
        }
        struct archive_entry *e = NULL;
        int count = 0;
        while ((r = archive_read_next_header(a, &e)) == ARCHIVE_OK) {
            char tmp[256];
            la_ssize_t n;
            size_t total = 0;
            while ((n = archive_read_data(a, tmp, sizeof(tmp))) > 0) total += (size_t)n;
            if (n < 0) {
                printf("verify-file %s: read_data=%s (%s)\n", fpath, ret_str((int)n),
                       archive_error_string(a) ? archive_error_string(a) : "none");
                archive_read_free(a);
                return 1;
            }
            printf("  [OK] %s (decl=%lld, read=%zu)\n",
                   archive_entry_pathname(e), (long long)archive_entry_size(e), total);
            count++;
        }
        printf("verify-file %s: status=%s entries=%d\n", fpath, ret_str(r), count);
        archive_read_free(a);
        return r == ARCHIVE_EOF ? 0 : 1;
    }

    const char *out_dir = argc > 1 ? argv[1] : ".";
    printf("=== P0-02: libarchive %s Core Format Matrix ===\n", archive_version_string());

    /* Build deterministic payloads: multi-file, empty file, long path (>260 chars), binary data */
    uint8_t text_a[4096];
    for (size_t i = 0; i < sizeof(text_a); i++) text_a[i] = (uint8_t)('A' + (i % 26));

    uint8_t bin_b[1024];
    for (size_t i = 0; i < sizeof(bin_b); i++) bin_b[i] = (uint8_t)(i & 0xFFu);

    char long_path[340];
    snprintf(long_path, sizeof(long_path),
             "deep/level_01/level_02/level_03/level_04/level_05/level_06/level_07/"
             "segment_aaaaaaaaaabbbbbbbbbbccccccccccdddddddddd/"
             "segment_eeeeeeeeeeffffffffffgggggggggghhhhhhhhhh/"
             "segment_iiiiiiiiiiijjjjjjjjjjkkkkkkkkkkllllllllll/"
             "long_filename_0123456789_0123456789_0123456789_test.txt");
    printf("Long path test length: %zu bytes\n\n", strlen(long_path));

    payload_item_t items[] = {
        {"hello.txt", (const uint8_t *)"hello arcx phase0\n", 18},
        {"empty.bin", (const uint8_t *)"", 0},
        {"dir/alpha_4k.txt", text_a, sizeof(text_a)},
        {"dir/binary_1k.bin", bin_b, sizeof(bin_b)},
        {long_path, (const uint8_t *)"deep payload verified", 21},
    };
    size_t n_items = sizeof(items) / sizeof(items[0]);

    const fmt_spec_t specs[] = {
        {"tar_ustar", archive_write_set_format_ustar, NULL, archive_read_support_format_tar, NULL, "ustar.tar"},
        {"tar_gnutar", archive_write_set_format_gnutar, NULL, archive_read_support_format_tar, NULL, "gnutar.tar"},
        {"pax_restricted", archive_write_set_format_pax_restricted, NULL, archive_read_support_format_tar, NULL, "pax_restr.tar"},
        {"pax", archive_write_set_format_pax, NULL, archive_read_support_format_tar, NULL, "pax.tar"},
        {"zip_deflate", archive_write_set_format_zip, set_zip_deflate, archive_read_support_format_zip, archive_read_support_format_zip_streamable, "deflate.zip"},
        {"zip_store", archive_write_set_format_zip, set_zip_store, archive_read_support_format_zip, archive_read_support_format_zip_streamable, "store.zip"},
        {"zip_zstd", archive_write_set_format_zip, set_zip_zstd, archive_read_support_format_zip, archive_read_support_format_zip_streamable, "zstd.zip"},
        {"7zip", archive_write_set_format_7zip, NULL, archive_read_support_format_7zip, NULL, "archive.7z"},
    };
    size_t n_specs = sizeof(specs) / sizeof(specs[0]);

    for (size_t i = 0; i < n_specs; i++) {
        const fmt_spec_t *sp = &specs[i];
        printf("[%s]\n", sp->label);

        /* 1. Seekable memory write -> seekable read & stream read */
        mem_buf_t mb_seek = {0};
        char wmsg[256] = {0}, rmsg_seek[256] = {0}, rmsg_stream[256] = {0};
        int wr_seek = run_write_test(sp, true, items, n_items, &mb_seek, NULL, wmsg, sizeof(wmsg));
        printf("  write(seek_mem)  : %s -> %s\n", wr_seek == 0 ? "PASS" : "FAIL", wmsg);
        if (wr_seek == 0) {
            int rs = verify_read_buffer(sp, &mb_seek, true, items, n_items, rmsg_seek, sizeof(rmsg_seek));
            int rst = verify_read_buffer(sp, &mb_seek, false, items, n_items, rmsg_stream, sizeof(rmsg_stream));
            printf("  read(seek_mem)   : %s -> %s\n", rs == 0 ? "PASS" : "FAIL", rmsg_seek);
            printf("  read(stream_cb)  : %s -> %s\n", rst == 0 ? "PASS" : "FAIL", rmsg_stream);
        }
        free(mb_seek.data);

        /* 2. Non-seekable stream callback write -> seekable read & stream read */
        mem_buf_t mb_stream = {0};
        char wmsg_s[256] = {0}, rs_s[256] = {0}, rst_s[256] = {0};
        int wr_stream = run_write_test(sp, false, items, n_items, &mb_stream, NULL, wmsg_s, sizeof(wmsg_s));
        printf("  write(stream_cb) : %s -> %s\n", wr_stream == 0 ? "PASS" : "FAIL", wmsg_s);
        if (wr_stream == 0) {
            int rs = verify_read_buffer(sp, &mb_stream, true, items, n_items, rs_s, sizeof(rs_s));
            int rst = verify_read_buffer(sp, &mb_stream, false, items, n_items, rst_s, sizeof(rst_s));
            printf("  read_from_stream(seek)   : %s -> %s\n", rs == 0 ? "PASS" : "FAIL", rs_s);
            printf("  read_from_stream(stream) : %s -> %s\n", rst == 0 ? "PASS" : "FAIL", rst_s);
        }
        free(mb_stream.data);

        /* 3. Write to disk for external tool cross-check */
        char disk_path[512];
        snprintf(disk_path, sizeof(disk_path), "%s/%s", out_dir, sp->disk_ext);
        mem_buf_t dummy = {0};
        char wmsg_d[256] = {0};
        int wr_disk = run_write_test(sp, false, items, n_items, &dummy, disk_path, wmsg_d, sizeof(wmsg_d));
        printf("  write(disk)      : %s -> %s (%s)\n", wr_disk == 0 ? "PASS" : "FAIL", disk_path, wmsg_d);

        /* 4. L4 micro-probe latency */
        measure_l4_probe_latency(sp);
        printf("\n");
    }

    (void)mem_seek_cb;
    return 0;
}
