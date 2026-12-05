#include <archive.h>
#include <archive_entry.h>
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <zlib.h>

/*
 * P0-06: Cancellation Latency (C11 stdatomic), Timeout, Resource-Limited Child Subprocess,
 * and Error-Granularity Probe
 */

static double mono_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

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

typedef struct mem_stream {
    const uint8_t *buf;
    size_t size;
    size_t pos;
    size_t chunk_cap;
    atomic_bool *cancel_flag;
    double deadline_ms;
    atomic_uint_fast64_t cb_calls;
    atomic_bool cb_aborted;
} mem_stream_t;

static la_ssize_t stream_read_cb(struct archive *a, void *client_data, const void **buff) {
    mem_stream_t *ms = (mem_stream_t *)client_data;
    atomic_fetch_add_explicit(&ms->cb_calls, 1, memory_order_relaxed);

    if (ms->cancel_flag && atomic_load_explicit(ms->cancel_flag, memory_order_acquire)) {
        atomic_store_explicit(&ms->cb_aborted, 1, memory_order_release);
        archive_set_error(a, ECANCELED, "Cancelled in read_callback");
        return -1;
    }
    if (ms->deadline_ms > 0.0 && mono_ms() >= ms->deadline_ms) {
        atomic_store_explicit(&ms->cb_aborted, 1, memory_order_release);
        archive_set_error(a, ETIMEDOUT, "Timed out in read_callback");
        return -1;
    }
    if (ms->pos >= ms->size) {
        *buff = NULL;
        return 0;
    }
    size_t avail = ms->size - ms->pos;
    size_t take = avail > ms->chunk_cap ? ms->chunk_cap : avail;
    *buff = ms->buf + ms->pos;
    ms->pos += take;
    return (la_ssize_t)take;
}

typedef struct cancel_trigger_args {
    atomic_bool *flag;
    unsigned delay_ms;
    double trigger_ms;
} cancel_trigger_args_t;

static void *cancel_thread_fn(void *arg) {
    cancel_trigger_args_t *ta = (cancel_trigger_args_t *)arg;
    struct timespec ts = {
        .tv_sec = (time_t)(ta->delay_ms / 1000u),
        .tv_nsec = (long)((ta->delay_ms % 1000u) * 1000000u)
    };
    nanosleep(&ts, NULL);
    ta->trigger_ms = mono_ms();
    atomic_store_explicit(ta->flag, 1, memory_order_release);
    return NULL;
}

typedef struct sample_blob {
    const char *kind;
    uint8_t *buf;
    size_t size;
} sample_blob_t;

/* Helper to build in-memory archive (semi-compressible or all-zero high-ratio bomb) */
static int build_sample(const char *kind, size_t payload_sz, int all_zero,
                        const char *xz_opts, sample_blob_t *out) {
    size_t cap = payload_sz + (size_t)2u * 1024u * 1024u;
    uint8_t *arch = malloc(cap);
    uint8_t *payload = malloc(payload_sz);
    if (!arch || !payload) {
        free(arch);
        free(payload);
        return -1;
    }
    if (all_zero) {
        memset(payload, 0, payload_sz);
    } else {
        uint32_t x = 0xCAFEBABEu;
        for (size_t i = 0; i < payload_sz; i++) {
            if ((i & 31u) < 16u) payload[i] = (uint8_t)('A' + (i % 26u));
            else {
                x ^= x << 13u;
                x ^= x >> 17u;
                x ^= x << 5u;
                payload[i] = (uint8_t)(x & 0xFFu);
            }
        }
    }

    struct archive *a = archive_write_new();
    if (strcmp(kind, "zip") == 0) {
        archive_write_set_format_zip(a);
    } else if (strcmp(kind, "tar_zst") == 0) {
        archive_write_set_format_pax_restricted(a);
        archive_write_add_filter_zstd(a);
    } else if (strcmp(kind, "tar_xz") == 0) {
        archive_write_set_format_pax_restricted(a);
        archive_write_add_filter_xz(a);
        if (xz_opts) archive_write_set_options(a, xz_opts);
    } else if (strcmp(kind, "tar_gz") == 0) {
        archive_write_set_format_pax_restricted(a);
        archive_write_add_filter_gzip(a);
    }

    size_t used = 0;
    if (archive_write_open_memory(a, arch, cap, &used) != ARCHIVE_OK) {
        fprintf(stderr, "build_sample(%s) open_memory failed: %s\n",
                kind, archive_error_string(a) ? archive_error_string(a) : "unknown");
        archive_write_free(a);
        free(arch);
        free(payload);
        return -1;
    }
    struct archive_entry *e = archive_entry_new();
    archive_entry_set_pathname(e, "big.bin");
    archive_entry_set_size(e, (la_int64_t)payload_sz);
    archive_entry_set_filetype(e, AE_IFREG);
    archive_entry_set_perm(e, 0644);
    archive_write_header(a, e);
    archive_entry_free(e);

    size_t off = 0;
    while (off < payload_sz) {
        size_t chunk = payload_sz - off;
        if (chunk > 1048576) chunk = 1048576;
        la_ssize_t w = archive_write_data(a, payload + off, chunk);
        if (w <= 0) {
            fprintf(stderr, "build_sample(%s) write_data failed: %s\n",
                    kind, archive_error_string(a) ? archive_error_string(a) : "unknown");
            archive_write_free(a);
            free(arch);
            free(payload);
            return -1;
        }
        off += (size_t)w;
    }
    archive_write_close(a);
    archive_write_free(a);
    free(payload);
    out->kind = kind;
    out->buf = arch;
    out->size = used;
    return 0;
}

typedef int (*child_fn_t)(void *ctx);

/* Run risky test inside isolated child with RLIMIT + parent hard timeout */
static int run_in_guarded_child(const char *label, unsigned hard_timeout_ms,
                                uint64_t rlimit_as_mb, child_fn_t fn, void *ctx) {
    fflush(stdout);
    pid_t pid = fork();
    if (pid < 0) {
        printf("CHILD_FORK_FAIL %s: %s\n", label, strerror(errno));
        return 1;
    }
    if (pid == 0) {
        setvbuf(stdout, NULL, _IONBF, 0);
        struct rlimit rl_cpu = {.rlim_cur = 15, .rlim_max = 15};
        setrlimit(RLIMIT_CPU, &rl_cpu);
#if defined(__has_feature)
#  if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
#    define ARCX_UNDER_SHADOW_SAN 1
#  endif
#endif
#if !defined(ARCX_UNDER_SHADOW_SAN) && (defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__))
#  define ARCX_UNDER_SHADOW_SAN 1
#endif

        if (rlimit_as_mb > 0) {
#ifdef ARCX_UNDER_SHADOW_SAN
            /* ASan/TSan reserve multi-TB shadow virtual memory; applying RLIMIT_AS causes mmap ENOMEM */
            (void)rlimit_as_mb;
#else
            rlim_t lim = (rlim_t)rlimit_as_mb * 1024u * 1024u;
            struct rlimit rl_as = {.rlim_cur = lim, .rlim_max = lim};
            setrlimit(RLIMIT_AS, &rl_as);
#endif
        }
        int r = fn(ctx);
        _exit(r);
    }

    double start = mono_ms();
    int status = 0;
    int killed_by_watchdog = 0;
    while (1) {
        pid_t w = waitpid(pid, &status, WNOHANG);
        if (w == pid) break;
        if (w < 0 && errno != EINTR) break;
        if (mono_ms() - start >= (double)hard_timeout_ms) {
            killed_by_watchdog = 1;
            kill(pid, SIGKILL);
            waitpid(pid, &status, 0);
            break;
        }
        struct timespec sl = {0, 2000000L}; /* 2 ms */
        nanosleep(&sl, NULL);
    }
    if (killed_by_watchdog) {
        printf("WATCHDOG_KILL %s after %.1f ms (hard_timeout=%u ms)\n",
               label, mono_ms() - start, hard_timeout_ms);
        return 1;
    }
    if (WIFSIGNALED(status)) {
        printf("CHILD_SIGNAL %s sig=%d\n", label, WTERMSIG(status));
        return 1;
    }
    return WEXITSTATUS(status);
}

static void setup_reader_for(struct archive *a, const char *kind) {
    if (strcmp(kind, "zip") == 0) {
        archive_read_support_format_zip_streamable(a);
    } else if (strcmp(kind, "tar_zst") == 0) {
        archive_read_support_format_tar(a);
        archive_read_support_filter_zstd(a);
    } else if (strcmp(kind, "tar_xz") == 0) {
        archive_read_support_format_tar(a);
        archive_read_support_filter_xz(a);
    } else if (strcmp(kind, "tar_gz") == 0) {
        archive_read_support_format_tar(a);
        archive_read_support_filter_gzip(a);
    }
}

static void run_cancel_blob(const char *label, const sample_blob_t *sb,
                            size_t chunk_cap, unsigned cancel_delay_ms,
                            unsigned soft_timeout_ms, int check_outer_loop) {
    atomic_bool cancel_flag = 0;
    mem_stream_t ms = {
        .buf = sb->buf,
        .size = sb->size,
        .pos = 0,
        .chunk_cap = chunk_cap,
        .cancel_flag = (cancel_delay_ms > 0) ? &cancel_flag : NULL,
        .deadline_ms = (soft_timeout_ms > 0) ? (mono_ms() + (double)soft_timeout_ms) : 0.0,
        .cb_calls = 0,
        .cb_aborted = 0
    };

    cancel_trigger_args_t ta = {.flag = &cancel_flag, .delay_ms = cancel_delay_ms, .trigger_ms = 0.0};
    pthread_t th;
    int started = 0;
    if (cancel_delay_ms > 0) {
        started = (pthread_create(&th, NULL, cancel_thread_fn, &ta) == 0);
    }

    struct archive *a = archive_read_new();
    setup_reader_for(a, sb->kind);
    archive_read_set_callback_data(a, &ms);
    archive_read_set_read_callback(a, stream_read_cb);

    double t_start = mono_ms();
    int ro = archive_read_open1(a);
    struct archive_entry *e = NULL;
    int rh = (ro == ARCHIVE_OK) ? archive_read_next_header(a, &e) : ro;

    const void *blk = NULL;
    size_t bsz = 0;
    la_int64_t off = 0;
    int rd = ARCHIVE_OK;
    size_t decoded_bytes = 0;
    if (rh == ARCHIVE_OK) {
        while ((rd = archive_read_data_block(a, &blk, &bsz, &off)) == ARCHIVE_OK) {
            decoded_bytes += bsz;
            if (check_outer_loop) {
                if (cancel_delay_ms > 0 && atomic_load_explicit(&cancel_flag, memory_order_acquire)) {
                    break;
                }
                if (soft_timeout_ms > 0 && mono_ms() >= ms.deadline_ms) {
                    break;
                }
            }
        }
    }
    double t_ret = mono_ms();

    if (started) pthread_join(th, NULL);

    double latency = (cancel_delay_ms > 0 && ta.trigger_ms > 0.0)
                         ? (t_ret - ta.trigger_ms)
                         : (t_ret - t_start);

    printf("  %-30s | arch=%zuB | dec=%zuB | cb=%llu(abort=%d) | open=%s hdr=%s blk=%s errno=%d msg=\"%s\" | elapsed=%.2fms latency=%.2fms\n",
           label, sb->size, decoded_bytes,
           (unsigned long long)atomic_load(&ms.cb_calls),
           (int)atomic_load(&ms.cb_aborted),
           ret_str(ro), ret_str(rh), ret_str(rd), archive_errno(a),
           archive_error_string(a) ? archive_error_string(a) : "none",
           t_ret - t_start, latency);

    archive_read_free(a);
}

typedef struct suite_samples {
    sample_blob_t large_zip;
    sample_blob_t large_zst;
    sample_blob_t large_xz;
    sample_blob_t bomb_zip;
    sample_blob_t bomb_zst;
    sample_blob_t bomb_xz;
    sample_blob_t err_samples[4]; /* zip, tar_gz, tar_zst, tar_xz */
} suite_samples_t;

static int child_cancel_suite(void *ctx) {
    const suite_samples_t *s = (const suite_samples_t *)ctx;
    printf("=== 1. Cancellation & High-Ratio Bomb Tests (Guarded Subprocess) ===\n");
    /* Large normal archives: test both callback-only (outer=0) and callback+outer loop check (outer=1) */
    run_cancel_blob("large_zip_cancel_10ms",       &s->large_zip, 16384, 10, 0, 1);
    run_cancel_blob("large_zstd_cancel_10ms",      &s->large_zst, 16384, 10, 0, 1);
    run_cancel_blob("large_xz_cancel_10ms",        &s->large_xz,  16384, 10, 0, 1);
    /* High-ratio 128 MiB zero bombs (callback-only vs callback+outer loop checkpoint!) */
    run_cancel_blob("bomb128M_zip_cb_only_5ms",    &s->bomb_zip,  4096,  5, 0, 0);
    run_cancel_blob("bomb128M_zstd_cb_only_5ms",   &s->bomb_zst,  4096,  5, 0, 0);
    run_cancel_blob("bomb128M_xz_cb_only_5ms",     &s->bomb_xz,   4096,  5, 0, 0);
    run_cancel_blob("bomb128M_xz_with_outer_5ms",  &s->bomb_xz,   4096,  5, 0, 1);
    /* Soft timeouts inside read_callback + outer checkpoint */
    run_cancel_blob("large_xz_timeout_20ms",       &s->large_xz,  16384, 0, 20, 1);
    run_cancel_blob("bomb128M_zstd_timeout_5ms",   &s->bomb_zst,  4096,  0,  5, 1);
    return 0;
}

static int child_next_header_cancel_suite(void *ctx) {
    const suite_samples_t *s = (const suite_samples_t *)ctx;
    printf("\n=== 2. Cancellation During archive_read_next_header (Pre-data phase) ===\n");

    atomic_bool cancel_flag = 1; /* already cancelled before next_header! */
    mem_stream_t ms = {
        .buf = s->large_xz.buf, .size = s->large_xz.size, .pos = 0, .chunk_cap = 1024,
        .cancel_flag = &cancel_flag, .deadline_ms = 0.0, .cb_calls = 0, .cb_aborted = 0
    };
    struct archive *a = archive_read_new();
    setup_reader_for(a, "tar_xz");
    archive_read_set_callback_data(a, &ms);
    archive_read_set_read_callback(a, stream_read_cb);

    double t0 = mono_ms();
    int ro = archive_read_open1(a);
    struct archive_entry *e = NULL;
    int rh = (ro == ARCHIVE_OK) ? archive_read_next_header(a, &e) : ro;
    double t1 = mono_ms();
    printf("  pre_cancelled_open_hdr: open=%s hdr=%s errno=%d msg=\"%s\" cb=%llu(abort=%d) elapsed=%.2fms\n",
           ret_str(ro), ret_str(rh), archive_errno(a),
           archive_error_string(a) ? archive_error_string(a) : "none",
           (unsigned long long)atomic_load(&ms.cb_calls),
           (int)atomic_load(&ms.cb_aborted),
           t1 - t0);
    archive_read_free(a);
    return 0;
}

static void inspect_corrupt(const char *label, const char *kind,
                            const uint8_t *buf, size_t sz) {
    struct archive *a = archive_read_new();
    setup_reader_for(a, kind);
    int ro = archive_read_open_memory(a, buf, sz);
    struct archive_entry *e = NULL;
    int rh = (ro == ARCHIVE_OK) ? archive_read_next_header(a, &e) : ro;
    const void *blk = NULL;
    size_t bsz = 0;
    la_int64_t off = 0;
    int rd = ARCHIVE_OK;
    size_t dec = 0;
    if (rh == ARCHIVE_OK) {
        while ((rd = archive_read_data_block(a, &blk, &bsz, &off)) == ARCHIVE_OK) {
            dec += bsz;
        }
    }
    int rh2 = (rh == ARCHIVE_OK && rd == ARCHIVE_EOF) ? archive_read_next_header(a, &e) : rh;
    printf("  %-28s | open=%s hdr=%s blk=%s hdr2=%s errno=%d msg=\"%s\" | dec=%zu\n",
           label, ret_str(ro), ret_str(rh), ret_str(rd), ret_str(rh2), archive_errno(a),
           archive_error_string(a) ? archive_error_string(a) : "none", dec);
    archive_read_free(a);
}

static int child_error_granularity_suite(void *ctx) {
    const suite_samples_t *s = (const suite_samples_t *)ctx;
    printf("\n=== 3. Error Granularity Matrix (CRC Error / Truncation / Unknown Method) ===\n");
    for (size_t i = 0; i < 4; i++) {
        const sample_blob_t *sb = &s->err_samples[i];
        const char *k = sb->kind;

        /* A. Truncated archive (50% cut) */
        inspect_corrupt(strcmp(k, "zip") == 0 ? "truncated_zip" :
                        strcmp(k, "tar_gz") == 0 ? "truncated_tar_gz" :
                        strcmp(k, "tar_zst") == 0 ? "truncated_tar_zst" : "truncated_tar_xz",
                        k, sb->buf, sb->size / 2);

        /* B. Payload corruption (flip byte inside early compressed payload: offset min(128, sz/4)) */
        uint8_t *bad = malloc(sb->size);
        memcpy(bad, sb->buf, sb->size);
        size_t flip_pos = sb->size > 200 ? 128 : (sb->size / 2);
        bad[flip_pos] ^= 0xFFu;
        inspect_corrupt(strcmp(k, "zip") == 0 ? "crc_corrupt_zip" :
                        strcmp(k, "tar_gz") == 0 ? "payload_corrupt_tar_gz" :
                        strcmp(k, "tar_zst") == 0 ? "crc_corrupt_tar_zst" : "crc_corrupt_tar_xz",
                        k, bad, sb->size);
        free(bad);

        /* B2. Trailer CRC corruption (flip last 6 bytes for tar_gz trailer) */
        if (strcmp(k, "tar_gz") == 0 && sb->size > 16) {
            uint8_t *tr = malloc(sb->size);
            memcpy(tr, sb->buf, sb->size);
            tr[sb->size - 6] ^= 0xFFu;
            inspect_corrupt("crc_trailer_corrupt_tar_gz", k, tr, sb->size);
            free(tr);
        }

        /* C. Unknown compression method in ZIP (patch Local Header & Central Dir method -> 99) */
        if (strcmp(k, "zip") == 0 && sb->size > 40) {
            uint8_t *unk = malloc(sb->size);
            memcpy(unk, sb->buf, sb->size);
            if (unk[0] == 'P' && unk[1] == 'K' && unk[2] == 3 && unk[3] == 4) {
                unk[8] = 99;
                unk[9] = 0;
            }
            for (size_t p = 0; p + 46 < sb->size; p++) {
                if (unk[p] == 'P' && unk[p + 1] == 'K' && unk[p + 2] == 1 && unk[p + 3] == 2) {
                    unk[p + 10] = 99;
                    unk[p + 11] = 0;
                }
            }
            inspect_corrupt("unknown_method99_zip", "zip", unk, sb->size);
            free(unk);
        }

        /* D. Invalid tar/filter magic */
        if (strcmp(k, "tar_xz") == 0 && sb->size > 16) {
            uint8_t *junk = malloc(sb->size);
            memcpy(junk, sb->buf, sb->size);
            junk[0] = 0xAAu;
            junk[1] = 0xBBu;
            inspect_corrupt("invalid_magic_for_tarxz", "tar_xz", junk, sb->size);
            free(junk);
        }
    }
    return 0;
}

/* ===== TASK-01: Single-pass .tar.gz outer gzip CRC32 + ISIZE + trailer verifier ===== */

typedef struct gzip_tee_verifier {
    const uint8_t *buf;
    size_t size;
    size_t pos;
    z_stream zs;
    int zs_init;
    int member_done;
    int z_err;
    char reason[96];
    uint64_t verified_members;
    uint64_t total_uncompressed;
} gzip_tee_verifier_t;

static int feed_zlib_chunk(gzip_tee_verifier_t *v, const uint8_t *data, size_t len) {
    uint8_t sink[16384];
    v->zs.next_in = (Bytef *)(uintptr_t)data;
    v->zs.avail_in = (uInt)len;

    while (v->zs.avail_in > 0) {
        if (v->member_done) {
            int r = inflateReset(&v->zs);
            if (r != Z_OK) {
                v->z_err = r;
                snprintf(v->reason, sizeof(v->reason), "inflateReset failed (%d)", r);
                return -1;
            }
            v->member_done = 0;
        }
        v->zs.next_out = sink;
        v->zs.avail_out = sizeof(sink);
        int zr = inflate(&v->zs, Z_NO_FLUSH);
        v->total_uncompressed += (sizeof(sink) - v->zs.avail_out);
        if (zr == Z_STREAM_END) {
            v->member_done = 1;
            v->verified_members++;
            continue;
        }
        if (zr != Z_OK && zr != Z_BUF_ERROR) {
            v->z_err = zr;
            snprintf(v->reason, sizeof(v->reason), "zlib=%d (%s)", zr,
                     v->zs.msg ? v->zs.msg : "error");
            return -1;
        }
        if (v->zs.avail_out > 0 && v->zs.avail_in == 0) break;
    }
    return 0;
}

static la_ssize_t gzip_tee_read_cb(struct archive *a, void *client_data, const void **buff) {
    (void)a;
    gzip_tee_verifier_t *v = (gzip_tee_verifier_t *)client_data;
    if (v->pos >= v->size) {
        *buff = NULL;
        return 0;
    }
    size_t take = v->size - v->pos;
    if (take > 4096u) take = 4096u;
    const uint8_t *chunk = v->buf + v->pos;
    v->pos += take;

    feed_zlib_chunk(v, chunk, take);
    *buff = chunk;
    return (la_ssize_t)take;
}

static int probe_targz_three_ways(const char *label, const uint8_t *buf, size_t sz, int expect_valid) {
    /* Mode A: Default libarchive tar.gz read loop */
    int res_a = ARCHIVE_OK;
    int err_a = 0;
    char msg_a[96] = "none";
    {
        struct archive *a = archive_read_new();
        archive_read_support_format_tar(a);
        archive_read_support_filter_gzip(a);
        res_a = archive_read_open_memory(a, buf, sz);
        if (res_a == ARCHIVE_OK) {
            struct archive_entry *e = NULL;
            while ((res_a = archive_read_next_header(a, &e)) == ARCHIVE_OK) {
                const void *b = NULL;
                size_t l = 0;
                la_int64_t o = 0;
                int rd;
                while ((rd = archive_read_data_block(a, &b, &l, &o)) == ARCHIVE_OK) {}
                if (rd != ARCHIVE_EOF) {
                    res_a = rd;
                    break;
                }
            }
        }
        err_a = archive_errno(a);
        if (archive_error_string(a)) snprintf(msg_a, sizeof(msg_a), "%s", archive_error_string(a));
        archive_read_free(a);
    }

    /* Mode B: libarchive with tar:read_concatenated_archives=1 (drains filter to EOF) */
    int res_b = ARCHIVE_OK;
    int err_b = 0;
    char msg_b[96] = "none";
    {
        struct archive *a = archive_read_new();
        archive_read_support_format_tar(a);
        archive_read_support_filter_gzip(a);
        archive_read_set_options(a, "read_concatenated_archives=1");
        res_b = archive_read_open_memory(a, buf, sz);
        if (res_b == ARCHIVE_OK) {
            struct archive_entry *e = NULL;
            while ((res_b = archive_read_next_header(a, &e)) == ARCHIVE_OK) {
                const void *b = NULL;
                size_t l = 0;
                la_int64_t o = 0;
                int rd;
                while ((rd = archive_read_data_block(a, &b, &l, &o)) == ARCHIVE_OK) {}
                if (rd != ARCHIVE_EOF) {
                    res_b = rd;
                    break;
                }
            }
        }
        err_b = archive_errno(a);
        if (archive_error_string(a)) snprintf(msg_b, sizeof(msg_b), "%s", archive_error_string(a));
        archive_read_free(a);
    }

    /* Mode C: ARCX single-pass read_callback tee + post-EOF drain with zlib(15+16) */
    const char *verdict_c = "PASS";
    int res_c_tar = ARCHIVE_OK;
    gzip_tee_verifier_t v;
    memset(&v, 0, sizeof(v));
    v.buf = buf;
    v.size = sz;
    snprintf(v.reason, sizeof(v.reason), "ok");
    if (inflateInit2(&v.zs, 15 + 16) != Z_OK) {
        verdict_c = "FAIL_INIT";
    } else {
        v.zs_init = 1;
        struct archive *a = archive_read_new();
        archive_read_support_format_tar(a);
        archive_read_support_filter_gzip(a);
        archive_read_set_options(a, "read_concatenated_archives=1");
        archive_read_set_callback_data(a, &v);
        archive_read_set_read_callback(a, gzip_tee_read_cb);
        res_c_tar = archive_read_open1(a);
        if (res_c_tar == ARCHIVE_OK) {
            struct archive_entry *e = NULL;
            while ((res_c_tar = archive_read_next_header(a, &e)) == ARCHIVE_OK) {
                const void *b = NULL;
                size_t l = 0;
                la_int64_t o = 0;
                int rd;
                while ((rd = archive_read_data_block(a, &b, &l, &o)) == ARCHIVE_OK) {}
                if (rd != ARCHIVE_EOF) {
                    res_c_tar = rd;
                    break;
                }
            }
        }
        archive_read_free(a);

        while (v.pos < v.size && v.z_err == 0) {
            size_t rem = v.size - v.pos;
            if (rem > 4096u) rem = 4096u;
            const uint8_t *chunk = v.buf + v.pos;
            v.pos += rem;
            feed_zlib_chunk(&v, chunk, rem);
        }

        if (v.z_err != 0) {
            verdict_c = "REJECT_ZLIB";
        } else if (res_c_tar != ARCHIVE_EOF) {
            verdict_c = "REJECT_TAR";
            snprintf(v.reason, sizeof(v.reason), "tar=%s", ret_str(res_c_tar));
        } else if (!v.member_done || v.verified_members == 0) {
            verdict_c = "REJECT_TRUNCATED_GZIP";
            snprintf(v.reason, sizeof(v.reason), "eof_before_Z_STREAM_END");
        }
        inflateEnd(&v.zs);
    }

    int c_is_pass = (strcmp(verdict_c, "PASS") == 0);
    int c_matches_expect = (c_is_pass == expect_valid);
    printf("  %-24s | expect=%-5s | default=%s(e=%d,\"%s\") | concat1=%s(e=%d,\"%s\") | arcx_zlib=%s(\"%s\",m=%llu) match=%s\n",
           label, expect_valid ? "VALID" : "FAIL",
           ret_str(res_a), err_a, msg_a,
           ret_str(res_b), err_b, msg_b,
           verdict_c, v.reason, (unsigned long long)v.verified_members,
           c_matches_expect ? "OK" : "MISMATCH");
    return c_matches_expect ? 0 : 1;
}

static int child_targz_integrity_suite(void *ctx) {
    const suite_samples_t *s = (const suite_samples_t *)ctx;
    const sample_blob_t *gz = &s->err_samples[1]; /* valid tar_gz */
    int fails = 0;
    printf("\n=== 4. TASK-01: .tar.gz Integrity Verification (Logical TAR EOF vs Physical GZIP Trailer) ===\n");

    fails += probe_targz_three_ways("targz_valid", gz->buf, gz->size, 1);

    uint8_t *bad_crc = malloc(gz->size);
    memcpy(bad_crc, gz->buf, gz->size);
    bad_crc[gz->size - 6] ^= 0xFFu;
    fails += probe_targz_three_ways("targz_corrupt_crc32", bad_crc, gz->size, 0);
    free(bad_crc);

    uint8_t *bad_isize = malloc(gz->size);
    memcpy(bad_isize, gz->buf, gz->size);
    bad_isize[gz->size - 2] ^= 0x01u;
    fails += probe_targz_three_ways("targz_corrupt_isize", bad_isize, gz->size, 0);
    free(bad_isize);

    fails += probe_targz_three_ways("targz_trunc_trailer4B", gz->buf, gz->size - 4u, 0);
    fails += probe_targz_three_ways("targz_trunc_mid50", gz->buf, gz->size / 2u, 0);

    uint8_t *junk = malloc(gz->size + 4u);
    memcpy(junk, gz->buf, gz->size);
    junk[gz->size + 0] = 0xDEu;
    junk[gz->size + 1] = 0xADu;
    junk[gz->size + 2] = 0xBEu;
    junk[gz->size + 3] = 0xEFu;
    fails += probe_targz_three_ways("targz_trailing_garbage", junk, gz->size + 4u, 0);
    free(junk);

    size_t cat_sz = gz->size * 2u;
    uint8_t *cat = malloc(cat_sz);
    memcpy(cat, gz->buf, gz->size);
    memcpy(cat + gz->size, gz->buf, gz->size);
    fails += probe_targz_three_ways("targz_concat_2members", cat, cat_sz, 1);
    free(cat);

    return fails == 0 ? 0 : 1;
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    printf("=== P0-06: Cancellation, Timeout & Error Granularity (%s) ===\n",
           archive_version_string());

    double tb0 = mono_ms();
    suite_samples_t s = {0};
    if (build_sample("zip",     (size_t)32u * 1024u * 1024u, 0, NULL, &s.large_zip) != 0 ||
        build_sample("tar_zst", (size_t)32u * 1024u * 1024u, 0, NULL, &s.large_zst) != 0 ||
        build_sample("tar_xz",  (size_t)16u * 1024u * 1024u, 0, "compression-level=1", &s.large_xz) != 0 ||
        build_sample("zip",     (size_t)128u * 1024u * 1024u, 1, NULL, &s.bomb_zip) != 0 ||
        build_sample("tar_zst", (size_t)128u * 1024u * 1024u, 1, NULL, &s.bomb_zst) != 0 ||
        build_sample("tar_xz",  (size_t)128u * 1024u * 1024u, 1, NULL, &s.bomb_xz) != 0 ||
        build_sample("zip",     131072, 0, NULL, &s.err_samples[0]) != 0 ||
        build_sample("tar_gz",  131072, 0, NULL, &s.err_samples[1]) != 0 ||
        build_sample("tar_zst", 131072, 0, NULL, &s.err_samples[2]) != 0 ||
        build_sample("tar_xz",  131072, 0, NULL, &s.err_samples[3]) != 0) {
        fprintf(stderr, "Failed to build shared samples\n");
        return 1;
    }
    printf("Fixture build elapsed: %.1f ms (zip=%zuB zst=%zuB xz=%zuB bomb_zip=%zuB bomb_zst=%zuB bomb_xz=%zuB)\n",
           mono_ms() - tb0, s.large_zip.size, s.large_zst.size, s.large_xz.size,
           s.bomb_zip.size, s.bomb_zst.size, s.bomb_xz.size);

    int r1 = run_in_guarded_child("cancel_suite", 10000, 1024, child_cancel_suite, &s);
    int r2 = run_in_guarded_child("next_hdr_cancel", 5000, 512, child_next_header_cancel_suite, &s);
    int r3 = run_in_guarded_child("error_granularity", 5000, 512, child_error_granularity_suite, &s);
    int r4 = run_in_guarded_child("targz_integrity", 5000, 512, child_targz_integrity_suite, &s);

    free(s.large_zip.buf);
    free(s.large_zst.buf);
    free(s.large_xz.buf);
    free(s.bomb_zip.buf);
    free(s.bomb_zst.buf);
    free(s.bomb_xz.buf);
    for (size_t i = 0; i < 4; i++) free(s.err_samples[i].buf);
    return (r1 == 0 && r2 == 0 && r3 == 0 && r4 == 0) ? 0 : 1;
}
