#include <archive.h>
#include <archive_entry.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <time.h>

/*
 * P0-03: libarchive 3.8.11 Filter, Compression-Level, Threads & Memory-Limit Probe
 * Filters: gzip, zstd, xz, bzip2, lz4
 * Modes:
 *   --options : probe valid/invalid write & read filter options + read memlimit enforcement
 *   --bench <filter> <threads> <level> : isolated single-process benchmark (wall, cpu, size, ru_maxrss)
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

static double ts_ms(clockid_t clk) {
    struct timespec ts;
    clock_gettime(clk, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

typedef struct filter_def {
    const char *name;
    int (*add_write)(struct archive *);
    int (*support_read)(struct archive *);
    const char *valid_level;
    const char *invalid_level;
} filter_def_t;

static const filter_def_t FILTERS[] = {
    {"gzip",  archive_write_add_filter_gzip,  archive_read_support_filter_gzip,  "6",  "99"},
    {"zstd",  archive_write_add_filter_zstd,  archive_read_support_filter_zstd,  "6",  "999"},
    {"xz",    archive_write_add_filter_xz,    archive_read_support_filter_xz,    "6",  "99"},
    {"bzip2", archive_write_add_filter_bzip2, archive_read_support_filter_bzip2, "6",  "99"},
    {"lz4",   archive_write_add_filter_lz4,   archive_read_support_filter_lz4,   "1",  "99"},
};

static const filter_def_t *find_filter(const char *name) {
    for (size_t i = 0; i < sizeof(FILTERS) / sizeof(FILTERS[0]); i++) {
        if (strcmp(FILTERS[i].name, name) == 0) return &FILTERS[i];
    }
    return NULL;
}

static void probe_write_opt(const filter_def_t *f, const char *opt, const char *val) {
    struct archive *a = archive_write_new();
    archive_write_set_format_pax_restricted(a);
    int rf = f->add_write(a);
    int ro = archive_write_set_filter_option(a, f->name, opt, val);
    const char *err = archive_error_string(a);
    printf("  write_opt(%-5s, %-18s = %-10s) -> add=%s opt=%s msg=%s\n",
           f->name, opt, val ? val : "NULL", ret_str(rf), ret_str(ro),
           err ? err : "none");
    archive_write_free(a);
}

static void probe_read_opt(const filter_def_t *f, const char *opt, const char *val) {
    struct archive *a = archive_read_new();
    archive_read_support_format_tar(a);
    int rf = f->support_read(a);
    int ro = archive_read_set_filter_option(a, f->name, opt, val);
    const char *err = archive_error_string(a);
    printf("  read_opt (%-5s, %-18s = %-10s) -> sup=%s opt=%s msg=%s\n",
           f->name, opt, val ? val : "NULL", ret_str(rf), ret_str(ro),
           err ? err : "none");
    archive_read_free(a);
}

static uint8_t *make_test_payload(size_t sz) {
    uint8_t *buf = malloc(sz);
    if (!buf) return NULL;
    /* Semi-compressible structured pattern (mixes repetition + PRNG variation) */
    uint32_t x = 0x12345678u;
    for (size_t i = 0; i < sz; i++) {
        if ((i & 63u) < 40u) {
            buf[i] = (uint8_t)('A' + ((i >> 6u) % 26u));
        } else {
            x ^= x << 13u;
            x ^= x >> 17u;
            x ^= x << 5u;
            buf[i] = (uint8_t)(x & 0x7Fu);
        }
    }
    return buf;
}

static int compress_buf(const filter_def_t *f, const char *level, const char *threads,
                        const uint8_t *payload, size_t payload_sz,
                        uint8_t *out_buf, size_t out_cap, size_t *out_used,
                        char *err_out, size_t err_cap) {
    struct archive *a = archive_write_new();
    archive_write_set_format_pax_restricted(a);
    int r = f->add_write(a);
    if (r != ARCHIVE_OK) {
        snprintf(err_out, err_cap, "add_write=%s (%s)", ret_str(r),
                 archive_error_string(a) ? archive_error_string(a) : "none");
        archive_write_free(a);
        return -1;
    }
    if (level != NULL) {
        r = archive_write_set_filter_option(a, f->name, "compression-level", level);
        if (r != ARCHIVE_OK) {
            snprintf(err_out, err_cap, "level=%s (%s)", ret_str(r),
                     archive_error_string(a) ? archive_error_string(a) : "none");
            archive_write_free(a);
            return -1;
        }
    }
    if (threads != NULL) {
        r = archive_write_set_filter_option(a, f->name, "threads", threads);
        if (r != ARCHIVE_OK) {
            snprintf(err_out, err_cap, "threads=%s (%s)", ret_str(r),
                     archive_error_string(a) ? archive_error_string(a) : "none");
            archive_write_free(a);
            return -1;
        }
    }
    r = archive_write_open_memory(a, out_buf, out_cap, out_used);
    if (r != ARCHIVE_OK) {
        snprintf(err_out, err_cap, "open=%s (%s)", ret_str(r),
                 archive_error_string(a) ? archive_error_string(a) : "none");
        archive_write_free(a);
        return -1;
    }
    struct archive_entry *e = archive_entry_new();
    archive_entry_set_pathname(e, "payload.bin");
    archive_entry_set_size(e, (la_int64_t)payload_sz);
    archive_entry_set_filetype(e, AE_IFREG);
    archive_entry_set_perm(e, 0644);
    r = archive_write_header(a, e);
    archive_entry_free(e);
    if (r != ARCHIVE_OK) {
        snprintf(err_out, err_cap, "header=%s (%s)", ret_str(r),
                 archive_error_string(a) ? archive_error_string(a) : "none");
        archive_write_free(a);
        return -1;
    }
    size_t off = 0;
    while (off < payload_sz) {
        size_t chunk = payload_sz - off;
        if (chunk > 1048576) chunk = 1048576;
        la_ssize_t w = archive_write_data(a, payload + off, chunk);
        if (w <= 0) {
            snprintf(err_out, err_cap, "write_data=%zd (%s)", w,
                     archive_error_string(a) ? archive_error_string(a) : "none");
            archive_write_free(a);
            return -1;
        }
        off += (size_t)w;
    }
    r = archive_write_close(a);
    if (r != ARCHIVE_OK) {
        snprintf(err_out, err_cap, "close=%s (%s)", ret_str(r),
                 archive_error_string(a) ? archive_error_string(a) : "none");
        archive_write_free(a);
        return -1;
    }
    archive_write_free(a);
    snprintf(err_out, err_cap, "OK");
    return 0;
}

static void test_xz_read_memlimit(void) {
    printf("=== Decompression Memory Limit Enforcement Test (XZ level=9 -> 64 MiB dict) ===\n");
    const size_t sz = (size_t)4u * 1024u * 1024u; /* 4 MiB payload with level=9 (liblzma uses 64MiB dict for level 9) */
    uint8_t *payload = make_test_payload(sz);
    uint8_t *arch = malloc(sz + 65536);
    size_t arch_sz = 0;
    char msg[256];
    const filter_def_t *xz = find_filter("xz");
    if (compress_buf(xz, "9", "1", payload, sz, arch, sz + 65536, &arch_sz, msg, sizeof(msg)) != 0) {
        printf("  XZ-9 setup failed: %s\n", msg);
        free(payload);
        free(arch);
        return;
    }
    printf("  XZ-9 archive created: %zu bytes\n", arch_sz);

    const char *limits[] = {"1048576", "8388608", "134217728", "0", "notanumber"};
    for (size_t i = 0; i < sizeof(limits) / sizeof(limits[0]); i++) {
        struct archive *ar = archive_read_new();
        archive_read_support_format_tar(ar);
        archive_read_support_filter_xz(ar);
        int ro = archive_read_set_filter_option(ar, "xz", "memlimit", limits[i]);
        int ropen = archive_read_open_memory(ar, arch, arch_sz);
        struct archive_entry *e = NULL;
        int rh = (ropen == ARCHIVE_OK) ? archive_read_next_header(ar, &e) : ropen;
        uint8_t sink[16384];
        la_ssize_t rd = 0;
        size_t total = 0;
        if (rh == ARCHIVE_OK) {
            while ((rd = archive_read_data(ar, sink, sizeof(sink))) > 0) {
                total += (size_t)rd;
            }
        }
        printf("  xz read memlimit=%-10s -> set_opt=%s open=%s hdr=%s data=%zd total=%zu err=%s\n",
               limits[i], ret_str(ro), ret_str(ropen), ret_str(rh), rd, total,
               archive_error_string(ar) ? archive_error_string(ar) : "none");
        archive_read_free(ar);
    }

    /* Check zstd read options for memory/window limits */
    const filter_def_t *zstd = find_filter("zstd");
    uint8_t *zarch = malloc(sz + 65536);
    size_t zarch_sz = 0;
    if (compress_buf(zstd, "19", "1", payload, sz, zarch, sz + 65536, &zarch_sz, msg, sizeof(msg)) == 0) {
        printf("  ZSTD-19 archive created: %zu bytes\n", zarch_sz);
        const char *zopts[] = {"memlimit", "windowLog", "max-window-size"};
        for (size_t i = 0; i < sizeof(zopts) / sizeof(zopts[0]); i++) {
            struct archive *ar = archive_read_new();
            archive_read_support_format_tar(ar);
            archive_read_support_filter_zstd(ar);
            int ro = archive_read_set_filter_option(ar, "zstd", zopts[i], "1048576");
            printf("  zstd read_opt(%-16s = 1048576) -> %s err=%s\n", zopts[i], ret_str(ro),
                   archive_error_string(ar) ? archive_error_string(ar) : "none");
            archive_read_free(ar);
        }
    }
    free(zarch);
    free(payload);
    free(arch);
    printf("\n");
}

static void run_options_matrix(void) {
    printf("=== Option & Parameter Probing Matrix (libarchive %s) ===\n", archive_version_string());
    for (size_t i = 0; i < sizeof(FILTERS) / sizeof(FILTERS[0]); i++) {
        const filter_def_t *f = &FILTERS[i];
        printf("[%s]\n", f->name);
        probe_write_opt(f, "compression-level", f->valid_level);
        probe_write_opt(f, "compression-level", f->invalid_level);
        probe_write_opt(f, "compression-level", "badstr");
        probe_write_opt(f, "threads", "1");
        probe_write_opt(f, "threads", "4");
        probe_write_opt(f, "threads", "0");
        probe_write_opt(f, "threads", "-1");
        probe_write_opt(f, "memlimit", "16777216");
        probe_write_opt(f, "windowLog", "20");
        probe_write_opt(f, "unknown-option", "1");
        probe_read_opt(f, "memlimit", "16777216");
        probe_read_opt(f, "threads", "2");
        probe_read_opt(f, "unknown-option", "1");
        printf("\n");
    }
    test_xz_read_memlimit();
}

static int run_bench(const char *fname, const char *threads, const char *level) {
    const filter_def_t *f = find_filter(fname);
    if (!f) {
        fprintf(stderr, "Unknown filter: %s\n", fname);
        return 2;
    }
    const size_t payload_sz = (size_t)32u * 1024u * 1024u; /* 32 MiB */
    uint8_t *payload = make_test_payload(payload_sz);
    size_t out_cap = payload_sz + ((size_t)4u * 1024u * 1024u);
    uint8_t *out = malloc(out_cap);
    size_t out_used = 0;
    char msg[256];

    double w0 = ts_ms(CLOCK_MONOTONIC);
    double c0 = ts_ms(CLOCK_PROCESS_CPUTIME_ID);
    int rc = compress_buf(f, level, threads, payload, payload_sz, out, out_cap, &out_used, msg, sizeof(msg));
    double c1 = ts_ms(CLOCK_PROCESS_CPUTIME_ID);
    double w1 = ts_ms(CLOCK_MONOTONIC);

    struct rusage ru;
    getrusage(RUSAGE_SELF, &ru);

    printf("BENCH %-5s threads=%-2s level=%-2s | status=%s | wall=%.1f ms | cpu=%.1f ms | out=%zu bytes | rss_kb=%ld | msg=%s\n",
           fname, threads ? threads : "-", level ? level : "-",
           rc == 0 ? "PASS" : "FAIL",
           w1 - w0, c1 - c0, out_used, ru.ru_maxrss, msg);

    free(out);
    free(payload);
    return rc == 0 ? 0 : 1;
}

int main(int argc, char **argv) {
    if (argc >= 2 && strcmp(argv[1], "--options") == 0) {
        run_options_matrix();
        return 0;
    }
    if (argc == 5 && strcmp(argv[1], "--bench") == 0) {
        const char *threads = strcmp(argv[3], "none") == 0 ? NULL : argv[3];
        const char *level = strcmp(argv[4], "none") == 0 ? NULL : argv[4];
        return run_bench(argv[2], threads, level);
    }
    fprintf(stderr, "Usage: %s --options | --bench <filter> <threads|none> <level|none>\n", argv[0]);
    return 2;
}
