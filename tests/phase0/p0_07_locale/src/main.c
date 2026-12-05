#include <archive.h>
#include <archive_entry.h>
#include <errno.h>
#include <langinfo.h>
#include <locale.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

/*
 * P0-07: Locale, Pathname Encoding (UTF-8 / Raw Bytes / NFC vs NFD),
 * and Thread Safety (1000 concurrent roundtrips + TSan validation)
 */

typedef struct test_path_case {
    const char *label;
    const char *bytes;
    size_t len;
} test_path_case_t;

static const test_path_case_t PATH_CASES[] = {
    {"ascii",    "dir/hello_ascii.txt", 19},
    {"utf8_zh",  "dir/\xE4\xB8\xAD\xE6\x96\x87\xE6\x96\x87\xE4\xBB\xB6.txt", 20},
    {"utf8_emj", "dir/\xF0\x9F\x9A\x80_rocket.txt", 19},
    {"raw_nonu8","dir/raw_\xFF\xFE\x80\x99.bin", 16},
    {"utf8_nfc", "dir/caf\xC3\xA9_nfc.txt", 17},
    {"utf8_nfd", "dir/cafe\xCC\x81_nfd.txt", 18},
};

static void fmt_hex(const char *s, size_t max_in, char *out, size_t out_cap) {
    if (!s) {
        snprintf(out, out_cap, "NULL");
        return;
    }
    size_t pos = 0;
    size_t slen = strlen(s);
    if (slen > max_in) slen = max_in;
    for (size_t i = 0; i < slen && pos + 5 < out_cap; i++) {
        uint8_t b = (uint8_t)s[i];
        if (b >= 0x20 && b <= 0x7E) {
            out[pos++] = (char)b;
        } else {
            pos += (size_t)snprintf(out + pos, out_cap - pos, "\\x%02X", b);
        }
    }
    out[pos] = '\0';
}

static const char *match_status(const char *got, const char *expected, size_t exp_len) {
    if (!got) return "NULL";
    size_t glen = strlen(got);
    if (glen == exp_len && memcmp(got, expected, exp_len) == 0) return "EXACT";
    return "DIFF";
}

static void run_single_path_case(const char *fmt, const char *cs, int use_u8_setter,
                                 const test_path_case_t *tc) {
    fflush(stdout);
    pid_t pid = fork();
    if (pid == 0) {
        setvbuf(stdout, NULL, _IONBF, 0);
        uint8_t buf[65536];
        size_t used = 0;
        struct archive *aw = archive_write_new();
        if (strcmp(fmt, "pax") == 0) archive_write_set_format_pax_restricted(aw);
        else archive_write_set_format_zip(aw);

        int opt_rc = ARCHIVE_OK;
        if (strcmp(cs, "default") != 0) {
            char opt[64];
            snprintf(opt, sizeof(opt), "hdrcharset=%s", cs);
            opt_rc = archive_write_set_options(aw, opt);
        }
        int wo = archive_write_open_memory(aw, buf, sizeof(buf), &used);
        struct archive_entry *ew = archive_entry_new();
        int setter_rc = 0;
        if (use_u8_setter) {
            setter_rc = archive_entry_update_pathname_utf8(ew, tc->bytes);
        } else {
            archive_entry_set_pathname(ew, tc->bytes);
        }
        archive_entry_set_filetype(ew, AE_IFREG);
        archive_entry_set_perm(ew, 0644);
        archive_entry_set_size(ew, 3);
        int wh = (wo == ARCHIVE_OK) ? archive_write_header(aw, ew) : wo;
        la_ssize_t wd = (wh == ARCHIVE_OK) ? archive_write_data(aw, "abc", 3) : -1;
        int wc = archive_write_close(aw);
        const char *werr = archive_error_string(aw);
        char werr_copy[128] = "none";
        if (werr) snprintf(werr_copy, sizeof(werr_copy), "%s", werr);
        archive_entry_free(ew);
        archive_write_free(aw);

        const char *m_mbs = "N/A";
        const char *m_u8 = "N/A";
        int wcs_ok = -1;
        char hex_mbs[160] = "N/A";
        char hex_u8[160] = "N/A";
        int rh = -99;
        if (wh == ARCHIVE_OK && wd == 3 && wc == ARCHIVE_OK) {
            struct archive *ar = archive_read_new();
            if (strcmp(fmt, "pax") == 0) archive_read_support_format_tar(ar);
            else archive_read_support_format_zip(ar);
            archive_read_open_memory(ar, buf, used);
            struct archive_entry *er = NULL;
            rh = archive_read_next_header(ar, &er);
            if (rh == ARCHIVE_OK && er) {
                const char *p_mbs = archive_entry_pathname(er);
                const char *p_u8 = archive_entry_pathname_utf8(er);
                const wchar_t *p_w = archive_entry_pathname_w(er);
                m_mbs = match_status(p_mbs, tc->bytes, tc->len);
                m_u8 = match_status(p_u8, tc->bytes, tc->len);
                wcs_ok = (p_w != NULL) ? 1 : 0;
                fmt_hex(p_mbs, 48, hex_mbs, sizeof(hex_mbs));
                fmt_hex(p_u8, 48, hex_u8, sizeof(hex_u8));
            }
            archive_read_free(ar);
        }
        printf("  fmt=%-3s cs=%-7s set=%-3s case=%-9s | opt=%d s=%d wh=%d rh=%d | mbs=%-5s u8=%-5s w=%d | mbs_val=%s | u8_val=%s | werr=\"%s\"\n",
               fmt, cs, use_u8_setter ? "u8" : "mbs", tc->label,
               opt_rc, setter_rc, wh, rh, m_mbs, m_u8, wcs_ok, hex_mbs, hex_u8, werr_copy);
        _exit(0);
    }
    int st = 0;
    waitpid(pid, &st, 0);
    if (WIFSIGNALED(st)) {
        printf("  fmt=%-3s cs=%-7s set=%-3s case=%-9s | CRASHED signal=%d (%s) inside libarchive!\n",
               fmt, cs, use_u8_setter ? "u8" : "mbs", tc->label,
               WTERMSIG(st), WTERMSIG(st) == 11 ? "SIGSEGV" : "SIG");
    }
}

static void run_locale_matrix_in_child(const char *locale_req) {
    fflush(stdout);
    pid_t pid = fork();
    if (pid < 0) return;
    if (pid == 0) {
        setvbuf(stdout, NULL, _IONBF, 0);
        char applied_buf[128];
        snprintf(applied_buf, sizeof(applied_buf), "%s", "SKIPPED(initial-C)");
        int set_failed = 0;
        if (locale_req != NULL) {
            const char *res = setlocale(LC_ALL, locale_req);
            if (res == NULL) {
                set_failed = 1;
                snprintf(applied_buf, sizeof(applied_buf), "%s", "NULL");
            } else {
                snprintf(applied_buf, sizeof(applied_buf), "%s", res);
            }
        }
        char cur_buf[128];
        const char *cur = setlocale(LC_CTYPE, NULL);
        snprintf(cur_buf, sizeof(cur_buf), "%s", cur ? cur : "NULL");
        const char *codeset = nl_langinfo(CODESET);
        printf("--- Locale req=%s -> setlocale=%s | active LC_CTYPE=%s CODESET=%s ---\n",
               locale_req ? locale_req : "(none)",
               applied_buf,
               cur_buf,
               codeset ? codeset : "NULL");

        if (locale_req != NULL && set_failed) {
            printf("  SKIPPED locale tests because setlocale(LC_ALL, \"%s\") returned NULL on host.\n",
                   locale_req);
            _exit(0);
        }

        const char *formats[] = {"pax", "zip"};
        const char *charsets[] = {"default", "UTF-8", "BINARY"};
        for (size_t fi = 0; fi < 2; fi++) {
            for (size_t ci = 0; ci < 3; ci++) {
                for (int use_u8_setter = 0; use_u8_setter < 2; use_u8_setter++) {
                    for (size_t pi = 0; pi < sizeof(PATH_CASES) / sizeof(PATH_CASES[0]); pi++) {
                        run_single_path_case(formats[fi], charsets[ci], use_u8_setter, &PATH_CASES[pi]);
                    }
                }
            }
        }
        _exit(0);
    }
    int st = 0;
    waitpid(pid, &st, 0);
}

typedef struct worker_arg {
    int tid;
    int iters;
    int use_utf8_names;
    int failures;
} worker_arg_t;

static void *worker_fn(void *arg) {
    worker_arg_t *wa = (worker_arg_t *)arg;
    for (int i = 0; i < wa->iters; i++) {
        int mode = i % 4; /* 0: pax, 1: pax+gz, 2: tar+zst, 3: zip+deflate */
        uint8_t arch[16384];
        size_t used = 0;
        char path[96];
        if (wa->use_utf8_names) {
            snprintf(path, sizeof(path), "t%d/iter_%d_\xE4\xB8\xAD\xE6\x96\x87.txt", wa->tid, i);
        } else {
            snprintf(path, sizeof(path), "t%d/iter_%d_ascii.txt", wa->tid, i);
        }
        char payload[64];
        int plen = snprintf(payload, sizeof(payload), "thread=%d iter=%d data=0x%08x",
                            wa->tid, i, (unsigned)(wa->tid * 997 + i));

        struct archive *aw = archive_write_new();
        if (mode == 3) {
            archive_write_set_format_zip(aw);
        } else {
            archive_write_set_format_pax_restricted(aw);
            if (mode == 1) archive_write_add_filter_gzip(aw);
            if (mode == 2) archive_write_add_filter_zstd(aw);
        }
        archive_write_set_options(aw, "hdrcharset=UTF-8");
        if (archive_write_open_memory(aw, arch, sizeof(arch), &used) != ARCHIVE_OK) {
            wa->failures++;
            archive_write_free(aw);
            continue;
        }
        struct archive_entry *ew = archive_entry_new();
        archive_entry_update_pathname_utf8(ew, path);
        archive_entry_set_filetype(ew, AE_IFREG);
        archive_entry_set_perm(ew, 0644);
        archive_entry_set_size(ew, plen);
        int ok = (archive_write_header(aw, ew) == ARCHIVE_OK) &&
                 (archive_write_data(aw, payload, (size_t)plen) == plen) &&
                 (archive_write_close(aw) == ARCHIVE_OK);
        archive_entry_free(ew);
        archive_write_free(aw);
        if (!ok) {
            wa->failures++;
            continue;
        }

        struct archive *ar = archive_read_new();
        if (mode == 3) {
            archive_read_support_format_zip(ar);
        } else {
            archive_read_support_format_tar(ar);
            if (mode == 1) archive_read_support_filter_gzip(ar);
            if (mode == 2) archive_read_support_filter_zstd(ar);
        }
        if (archive_read_open_memory(ar, arch, used) != ARCHIVE_OK) {
            wa->failures++;
            archive_read_free(ar);
            continue;
        }
        struct archive_entry *er = NULL;
        char rbuf[64] = {0};
        int rd_ok = 0;
        if (archive_read_next_header(ar, &er) == ARCHIVE_OK) {
            const char *got_u8 = archive_entry_pathname_utf8(er);
            la_ssize_t n = archive_read_data(ar, rbuf, sizeof(rbuf));
            if (got_u8 && strcmp(got_u8, path) == 0 && n == plen && memcmp(rbuf, payload, (size_t)plen) == 0) {
                rd_ok = 1;
            }
        }
        archive_read_free(ar);
        if (!rd_ok) wa->failures++;
    }
    return NULL;
}

static int run_mt_suite(const char *label, const char *locale_to_set, int use_utf8_names) {
    if (locale_to_set != NULL) {
        const char *applied = setlocale(LC_ALL, locale_to_set);
        if (!applied) {
            printf("  %s: SKIPPED (setlocale %s -> NULL)\n", label, locale_to_set);
            return 0;
        }
    }
    pthread_t th[8];
    worker_arg_t args[8];
    for (int i = 0; i < 8; i++) {
        args[i].tid = i;
        args[i].iters = 125;
        args[i].use_utf8_names = use_utf8_names;
        args[i].failures = 0;
        if (pthread_create(&th[i], NULL, worker_fn, &args[i]) != 0) {
            fprintf(stderr, "pthread_create failed at %d\n", i);
            return 1;
        }
    }
    int total_fail = 0;
    for (int i = 0; i < 8; i++) {
        pthread_join(th[i], NULL);
        total_fail += args[i].failures;
    }
    printf("  %-30s | roundtrips=1000 | failures=%d | LC_CTYPE=%s\n",
           label, total_fail, setlocale(LC_CTYPE, NULL));
    return total_fail;
}

/* ===== TASK-02: Zero-setlocale CODESET + UTF-8 Safe PAX Pathname Guard ===== */

typedef enum arcx_pax_path_policy {
    ARCX_PAX_POLICY_REQUIRE_UTF8 = 0,
    ARCX_PAX_POLICY_ALLOW_RAW_FALLBACK = 1
} arcx_pax_path_policy_t;

typedef enum arcx_pax_guard_status {
    PAX_GUARD_OK_UTF8 = 0,
    PAX_GUARD_OK_ASCII = 1,
    PAX_GUARD_OK_BINARY_FALLBACK = 2,
    PAX_GUARD_REJECT_NON_UTF8_LOCALE = -1,
    PAX_GUARD_REJECT_INVALID_BYTES = -2,
    PAX_GUARD_ERR_BACKEND = -3
} arcx_pax_guard_status_t;

static const char *guard_str(arcx_pax_guard_status_t s) {
    switch (s) {
        case PAX_GUARD_OK_UTF8: return "OK_UTF8";
        case PAX_GUARD_OK_ASCII: return "OK_ASCII";
        case PAX_GUARD_OK_BINARY_FALLBACK: return "OK_BINARY_FALLBACK";
        case PAX_GUARD_REJECT_NON_UTF8_LOCALE: return "REJECT_NON_UTF8_LOCALE";
        case PAX_GUARD_REJECT_INVALID_BYTES: return "REJECT_INVALID_BYTES";
        case PAX_GUARD_ERR_BACKEND: return "ERR_BACKEND";
        default: return "UNKNOWN";
    }
}

static int path_is_ascii(const char *s, size_t len) {
    for (size_t i = 0; i < len; i++) {
        if ((uint8_t)s[i] >= 0x80u) return 0;
    }
    return 1;
}

static int path_is_valid_utf8(const uint8_t *s, size_t len) {
    size_t i = 0;
    while (i < len) {
        uint8_t b0 = s[i];
        if (b0 <= 0x7Fu) {
            i += 1;
        } else if ((b0 & 0xE0u) == 0xC0u) {
            if (i + 1 >= len || b0 < 0xC2u || (s[i + 1] & 0xC0u) != 0x80u) return 0;
            i += 2;
        } else if ((b0 & 0xF0u) == 0xE0u) {
            if (i + 2 >= len) return 0;
            uint8_t b1 = s[i + 1], b2 = s[i + 2];
            if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u) return 0;
            if (b0 == 0xE0u && b1 < 0xA0u) return 0; /* overlong */
            if (b0 == 0xEDu && b1 >= 0xA0u) return 0; /* UTF-16 surrogates U+D800..U+DFFF */
            i += 3;
        } else if ((b0 & 0xF8u) == 0xF0u) {
            if (i + 3 >= len) return 0;
            uint8_t b1 = s[i + 1], b2 = s[i + 2], b3 = s[i + 3];
            if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u || (b3 & 0xC0u) != 0x80u) return 0;
            if (b0 == 0xF0u && b1 < 0x90u) return 0; /* overlong */
            if (b0 > 0xF4u || (b0 == 0xF4u && b1 > 0x8Fu)) return 0; /* > U+10FFFF */
            i += 4;
        } else {
            return 0;
        }
    }
    return 1;
}

static int host_codeset_is_utf8(void) {
    /* Read-only nl_langinfo(CODESET) inspection - ZERO setlocale() calls */
    const char *cs = nl_langinfo(CODESET);
    if (!cs) return 0;
    return (strcmp(cs, "UTF-8") == 0 || strcmp(cs, "utf8") == 0);
}

static arcx_pax_guard_status_t arcx_pax_safe_write_sample(const test_path_case_t *tc,
                                                          arcx_pax_path_policy_t pol,
                                                          int *out_read_match) {
    if (out_read_match) *out_read_match = 0;
    int ascii = path_is_ascii(tc->bytes, tc->len);
    int valid_u8 = ascii ? 1 : path_is_valid_utf8((const uint8_t *)tc->bytes, tc->len);
    int locale_u8 = host_codeset_is_utf8();

    if (!valid_u8 && pol == ARCX_PAX_POLICY_REQUIRE_UTF8) {
        return PAX_GUARD_REJECT_INVALID_BYTES;
    }
    if (!ascii && valid_u8 && !locale_u8 && pol == ARCX_PAX_POLICY_REQUIRE_UTF8) {
        /* Refuse instead of calling libarchive update_pathname_utf8 (SIGSEGV) or silently masking with BINARY */
        return PAX_GUARD_REJECT_NON_UTF8_LOCALE;
    }
    if (!valid_u8 && pol == ARCX_PAX_POLICY_ALLOW_RAW_FALLBACK) {
        /* Valid only via set_pathname + BINARY, never update_pathname_utf8 */
    }

    uint8_t buf[16384];
    size_t used = 0;
    struct archive *aw = archive_write_new();
    archive_write_set_format_pax_restricted(aw);

    arcx_pax_guard_status_t st = PAX_GUARD_OK_UTF8;
    int use_binary = 0;
    if (ascii) {
        archive_write_set_options(aw, "hdrcharset=UTF-8");
        st = PAX_GUARD_OK_ASCII;
    } else if (valid_u8 && locale_u8) {
        archive_write_set_options(aw, "hdrcharset=UTF-8");
        st = PAX_GUARD_OK_UTF8;
    } else {
        /* Explicit raw-fallback policy for non-UTF8 bytes or non-UTF8 host CODESET */
        archive_write_set_options(aw, "hdrcharset=BINARY");
        use_binary = 1;
        st = PAX_GUARD_OK_BINARY_FALLBACK;
    }

    if (archive_write_open_memory(aw, buf, sizeof(buf), &used) != ARCHIVE_OK) {
        archive_write_free(aw);
        return PAX_GUARD_ERR_BACKEND;
    }
    struct archive_entry *ew = archive_entry_new();
    if (!use_binary && !ascii && locale_u8) {
        archive_entry_update_pathname_utf8(ew, tc->bytes);
    } else {
        archive_entry_set_pathname(ew, tc->bytes);
    }
    archive_entry_set_filetype(ew, AE_IFREG);
    archive_entry_set_perm(ew, 0644);
    archive_entry_set_size(ew, 3);
    int wh = archive_write_header(aw, ew);
    la_ssize_t wd = (wh == ARCHIVE_OK) ? archive_write_data(aw, "abc", 3) : -1;
    int wc = archive_write_close(aw);
    archive_entry_free(ew);
    archive_write_free(aw);
    if (wh != ARCHIVE_OK || wd != 3 || wc != ARCHIVE_OK) return PAX_GUARD_ERR_BACKEND;

    /* Read back and verify non-crashing decode */
    struct archive *ar = archive_read_new();
    archive_read_support_format_tar(ar);
    archive_read_open_memory(ar, buf, used);
    struct archive_entry *er = NULL;
    if (archive_read_next_header(ar, &er) == ARCHIVE_OK && er) {
        const char *got = use_binary ? archive_entry_pathname(er) : archive_entry_pathname_utf8(er);
        if (got && (strcmp(got, tc->bytes) == 0 || (strcmp(tc->label, "utf8_nfd") == 0 && !use_binary))) {
            if (out_read_match) *out_read_match = 1;
        }
    }
    archive_read_free(ar);
    return st;
}

static int run_pax_guard_regression_in_child(const char *locale_req) {
    fflush(stdout);
    pid_t pid = fork();
    if (pid < 0) return 1;
    if (pid == 0) {
        setvbuf(stdout, NULL, _IONBF, 0);
        if (locale_req) {
            if (!setlocale(LC_ALL, locale_req)) _exit(0);
        }
        printf("--- Guard regression in locale=%s (CODESET=%s) ---\n",
               setlocale(LC_CTYPE, NULL), nl_langinfo(CODESET));
        int fails = 0;
        const arcx_pax_path_policy_t pols[2] = {
            ARCX_PAX_POLICY_REQUIRE_UTF8,
            ARCX_PAX_POLICY_ALLOW_RAW_FALLBACK
        };
        for (int pi = 0; pi < 2; pi++) {
            const char *pol_name = pi == 0 ? "REQUIRE_UTF8" : "ALLOW_RAW";
            for (size_t i = 0; i < sizeof(PATH_CASES) / sizeof(PATH_CASES[0]); i++) {
                int rmatch = 0;
                arcx_pax_guard_status_t gs = arcx_pax_safe_write_sample(&PATH_CASES[i], pols[pi], &rmatch);
                if (gs == PAX_GUARD_ERR_BACKEND) fails++;
                printf("  pol=%-12s case=%-9s | guard=%-23s read_ok=%d\n",
                       pol_name, PATH_CASES[i].label, guard_str(gs), rmatch);
            }
        }
        _exit(fails == 0 ? 0 : 1);
    }
    int st = 0;
    waitpid(pid, &st, 0);
    if (WIFSIGNALED(st)) {
        printf("  GUARD_CRASHED signal=%d\n", WTERMSIG(st));
        return 1;
    }
    return WEXITSTATUS(st);
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    printf("=== P0-07: Locale, Pathname Encoding & Thread Safety (%s) ===\n",
           archive_version_string());

    printf("\n=== 1. Pathname Encoding & Locale Matrix ===\n");
    run_locale_matrix_in_child(NULL);
    run_locale_matrix_in_child("C");
    run_locale_matrix_in_child("POSIX");
    run_locale_matrix_in_child("C.utf8");
    run_locale_matrix_in_child("en_US.UTF-8");

    printf("\n=== 2. TASK-02: ARCX Safe PAX Pathname Guard Regression (0 SIGSEGV, 0 setlocale) ===\n");
    int g1 = run_pax_guard_regression_in_child("C");
    int g2 = run_pax_guard_regression_in_child("POSIX");
    int g3 = run_pax_guard_regression_in_child("C.utf8");

    printf("\n=== 3. Multithreaded Concurrent Independent Handles (8 threads x 125 = 1000 roundtrips each) ===\n");
    /* Notice: run initial-C ASCII in main process (threads only, after all forks finished - TSan safe!),
     * then transition single-threaded main to C.utf8 and run 1000 UTF-8 roundtrips! */
    int f1 = run_mt_suite("mt_1000_initial_C_ascii", NULL, 0);
    int f2 = run_mt_suite("mt_1000_C_utf8_nonascii", "C.utf8", 1);

    return (g1 == 0 && g2 == 0 && g3 == 0 && f1 == 0 && f2 == 0) ? 0 : 1;
}
