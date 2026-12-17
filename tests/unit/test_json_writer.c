#include "arcx/arcx.h"
#include "core/json_writer.h"
#include "path/path_internal.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ASSERT_TRUE(cond) \
    do { \
        if (!(cond)) { \
            fprintf(stderr, "FAIL (%s:%d): %s\n", __FILE__, __LINE__, #cond); \
            exit(1); \
        } \
    } while (0)

/* --------------------- Custom Sink Fixtures --------------------- */

typedef struct test_short_sink {
    char *data;
    size_t len;
    size_t cap;
    size_t chunk_limit;
    size_t call_count;
    size_t fail_on_call; /* 1-based; 0 = never fail */
    int return_zero_progress;
    int return_overrun;
} test_short_sink;

static arcx_result_status test_sink_cb(
    const void *data,
    size_t len,
    size_t *out_written,
    void *user_data
) {
    test_short_sink *s = (test_short_sink *)user_data;
    s->call_count += 1u;
    if (s->fail_on_call != 0u && s->call_count >= s->fail_on_call) {
        *out_written = 0u;
        return ARCX_STATUS_ERROR;
    }
    if (s->return_zero_progress != 0) {
        *out_written = 0u;
        return ARCX_STATUS_OK;
    }
    if (s->return_overrun != 0) {
        *out_written = len + 1u;
        return ARCX_STATUS_OK;
    }
    size_t take = (s->chunk_limit > 0u && s->chunk_limit < len) ? s->chunk_limit : len;
    if (s->len + take + 1u > s->cap) {
        size_t next_cap = (s->cap == 0u) ? 512u : s->cap * 2u;
        while (next_cap < s->len + take + 1u) {
            next_cap *= 2u;
        }
        char *nb = (char *)realloc(s->data, next_cap);
        ASSERT_TRUE(nb != NULL);
        s->data = nb;
        s->cap = next_cap;
    }
    memcpy(s->data + s->len, data, take);
    s->len += take;
    s->data[s->len] = '\0';
    *out_written = take;
    return ARCX_STATUS_OK;
}

/* --------------------- OOM Fault Injection Hooks --------------------- */

typedef struct test_oom_state {
    size_t alloc_calls;
    size_t fail_at; /* 1-based; 0 = no fail */
} test_oom_state;

static void *test_oom_alloc(size_t size, void *ud) {
    test_oom_state *st = (test_oom_state *)ud;
    st->alloc_calls += 1u;
    if (st->fail_at != 0u && st->alloc_calls == st->fail_at) {
        return NULL;
    }
    return malloc(size);
}

static void *test_oom_realloc(void *ptr, size_t new_size, void *ud) {
    test_oom_state *st = (test_oom_state *)ud;
    st->alloc_calls += 1u;
    if (st->fail_at != 0u && st->alloc_calls == st->fail_at) {
        return NULL;
    }
    return realloc(ptr, new_size);
}

static void test_oom_free(void *ptr, void *ud) {
    (void)ud;
    free(ptr);
}

/* --------------------- Test Cases (1..20 + Envelope) --------------------- */

static void test_01_02_03_04_strings_and_escapes(void) {
    arcx_json_buffer buf;
    arcx_error *err = NULL;
    ASSERT_TRUE(arcx_json_buffer_init(&buf, 0u, ARCX_JSON_DEFAULT_MAX_BUF, &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(err == NULL);

    arcx_json_writer *w = NULL;
    ASSERT_TRUE(arcx_json_writer_create_buffer(&buf, 0u, &w, &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(w != NULL && err == NULL);

    /* Case 1: empty string; Case 2: quotes & backslash; Case 3: all 0x00..0x1F; Case 4: embedded NUL */
    char all_ctrl[32];
    for (size_t i = 0u; i < 32u; ++i) {
        all_ctrl[i] = (char)i;
    }
    const char nul_str[7] = { 'a', 'b', 'c', '\0', 'd', 'e', 'f' };
    const char nul_key[5] = { 'k', '\0', '1', '"', '\\' };

    ASSERT_TRUE(arcx_json_begin_object(w, &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_key(w, "empty", &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_string_n(w, "", 0u, &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_key(w, "", &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_string(w, "q\"and\\slash", &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_key(w, "all_ctrl", &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_string_n(w, all_ctrl, sizeof(all_ctrl), &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_key_n(w, nul_key, sizeof(nul_key), &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_string_n(w, nul_str, sizeof(nul_str), &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_end_object(w, &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_writer_finish(w, &err) == ARCX_STATUS_OK);

    ASSERT_TRUE(strstr(buf.data, "\"empty\":\"\"") != NULL);
    ASSERT_TRUE(strstr(buf.data, "\"\":\"q\\\"and\\\\slash\"") != NULL);
    ASSERT_TRUE(strstr(buf.data, "\\u0000") != NULL);
    ASSERT_TRUE(strstr(buf.data, "\\b\\t\\n\\u000b\\f\\r") != NULL);
    ASSERT_TRUE(strstr(buf.data, "\\u001f") != NULL);
    ASSERT_TRUE(strstr(buf.data, "\"abc\\u0000def\"") != NULL);
    /* Verify no raw NUL bytes inside output JSON string buffer */
    ASSERT_TRUE(strlen(buf.data) == buf.len);

    arcx_json_writer_destroy(w);
    arcx_json_buffer_destroy(&buf);
}

static void test_05_06_cjk_emoji_and_numbers(void) {
    arcx_json_buffer buf;
    arcx_error *err = NULL;
    ASSERT_TRUE(arcx_json_buffer_init(&buf, 64u, ARCX_JSON_DEFAULT_MAX_BUF, &err) == ARCX_STATUS_OK);
    arcx_json_writer *w = NULL;
    ASSERT_TRUE(arcx_json_writer_create_buffer(&buf, 0u, &w, &err) == ARCX_STATUS_OK);

    /* Case 5: CJK; Case 6: 4-byte UTF-8 Emoji */
    const char *cjk = "\xE4\xB8\xAD\xE6\x96\x87\xE6\xB5\x8B\xE8\xAF\x95_\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E_\xED\x95\x9C\xEA\xB5\xAD\xEC\x96\xB4";
    const char *emoji = "\xF0\x9F\x93\xA6\xF0\x9F\x94\x92\xF0\x9F\x9A\x80";

    ASSERT_TRUE(arcx_json_begin_object(w, &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_key(w, "cjk", &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_string(w, cjk, &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_key(w, "emoji", &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_string(w, emoji, &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_key(w, "i64_min", &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_int64(w, INT64_MIN, &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_key(w, "i64_max", &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_int64(w, INT64_MAX, &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_key(w, "u64_max", &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_uint64(w, UINT64_MAX, &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_key(w, "b_true", &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_bool(w, 1, &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_key(w, "b_false", &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_bool(w, 0, &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_key(w, "nil", &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_null(w, &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_end_object(w, &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_writer_finish(w, &err) == ARCX_STATUS_OK);

    ASSERT_TRUE(strstr(buf.data, "-9223372036854775808") != NULL);
    ASSERT_TRUE(strstr(buf.data, "18446744073709551615") != NULL);
    ASSERT_TRUE(strstr(buf.data, emoji) != NULL);

    arcx_json_writer_destroy(w);
    arcx_json_buffer_destroy(&buf);
}

static void expect_utf8_rejected(const char *bad_bytes, size_t bad_len) {
    arcx_json_buffer buf;
    arcx_error *err = NULL;
    ASSERT_TRUE(arcx_json_buffer_init(&buf, 32u, 4096u, &err) == ARCX_STATUS_OK);
    arcx_json_writer *w = NULL;
    ASSERT_TRUE(arcx_json_writer_create_buffer(&buf, 0u, &w, &err) == ARCX_STATUS_OK);

    ASSERT_TRUE(arcx_json_begin_object(w, &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_key(w, "v", &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_string_n(w, bad_bytes, bad_len, &err) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(err != NULL);
    ASSERT_TRUE(arcx_error_get_category(err) == ARCX_ERR_INVALID_ARGUMENT);
    arcx_error_free(err);
    err = NULL;

    ASSERT_TRUE(arcx_json_writer_has_error(w) == 1);
    ASSERT_TRUE(arcx_json_writer_get_state(w) == ARCX_JSON_DOC_ERROR);
    /* Sticky error must block any further completion */
    ASSERT_TRUE(arcx_json_end_object(w, &err) == ARCX_STATUS_ERROR);
    arcx_error_free(err);
    err = NULL;
    ASSERT_TRUE(arcx_json_writer_finish(w, &err) == ARCX_STATUS_ERROR);
    arcx_error_free(err);
    /* Invalid bytes must never have been written to buffer */
    ASSERT_TRUE(buf.len == 0u || strstr(buf.data, "}") == NULL);

    arcx_json_writer_destroy(w);
    arcx_json_buffer_destroy(&buf);

    /* Also verify invalid key fails cleanly before emitting invalid bytes */
    ASSERT_TRUE(arcx_json_buffer_init(&buf, 32u, 4096u, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_writer_create_buffer(&buf, 0u, &w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_begin_object(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_key_n(w, bad_bytes, bad_len, NULL) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(arcx_json_writer_has_error(w) == 1);
    arcx_json_writer_destroy(w);
    arcx_json_buffer_destroy(&buf);
}

static void test_07_08_09_10_invalid_utf8(void) {
    /* 7. Truncated UTF-8 */
    const char trunc2[] = { '\xC3' };
    const char trunc3[] = { '\xE4', '\xB8' };
    const char trunc4[] = { '\xF0', '\x9F', '\x93' };
    expect_utf8_rejected(trunc2, sizeof(trunc2));
    expect_utf8_rejected(trunc3, sizeof(trunc3));
    expect_utf8_rejected(trunc4, sizeof(trunc4));

    /* 8. 0xFF illegal byte, isolated continuation 0x80, > U+10FFFF */
    const char ff[] = { 'a', '\xFF', 'b' };
    const char cont[] = { '\x80' };
    const char over_10ffff[] = { '\xF4', '\x90', '\x80', '\x80' };
    expect_utf8_rejected(ff, sizeof(ff));
    expect_utf8_rejected(cont, sizeof(cont));
    expect_utf8_rejected(over_10ffff, sizeof(over_10ffff));

    /* 9. Overlong encoding (2, 3, 4 byte) */
    const char over2[] = { '\xC0', '\xAF' };
    const char over3[] = { '\xE0', '\x80', '\xAF' };
    const char over4[] = { '\xF0', '\x80', '\x80', '\xAF' };
    expect_utf8_rejected(over2, sizeof(over2));
    expect_utf8_rejected(over3, sizeof(over3));
    expect_utf8_rejected(over4, sizeof(over4));

    /* 10. Surrogate codepoints (U+D800, U+DFFF) */
    const char sur_lo[] = { '\xED', '\xA0', '\x80' };
    const char sur_hi[] = { '\xED', '\xBF', '\xBF' };
    expect_utf8_rejected(sur_lo, sizeof(sur_lo));
    expect_utf8_rejected(sur_hi, sizeof(sur_hi));
}

static void test_11_12_13_14_structural_state_machine(void) {
    arcx_json_buffer buf;
    arcx_error *err = NULL;

    /* 11. Exceeding max_depth (allowed 3, attempt 4) */
    ASSERT_TRUE(arcx_json_buffer_init(&buf, 32u, 4096u, NULL) == ARCX_STATUS_OK);
    arcx_json_writer *w = NULL;
    ASSERT_TRUE(arcx_json_writer_create_buffer(&buf, 3u, &w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_begin_array(w, NULL) == ARCX_STATUS_OK); /* depth 1 */
    ASSERT_TRUE(arcx_json_begin_array(w, NULL) == ARCX_STATUS_OK); /* depth 2 */
    ASSERT_TRUE(arcx_json_begin_array(w, NULL) == ARCX_STATUS_OK); /* depth 3 */
    ASSERT_TRUE(arcx_json_writer_get_depth(w) == 3u);
    ASSERT_TRUE(arcx_json_begin_array(w, &err) == ARCX_STATUS_ERROR); /* depth 4 rejected */
    ASSERT_TRUE(err != NULL && arcx_error_get_category(err) == ARCX_ERR_RESOURCE_LIMIT);
    arcx_error_free(err);
    err = NULL;
    ASSERT_TRUE(arcx_json_writer_has_error(w) == 1);
    arcx_json_writer_destroy(w);
    arcx_json_buffer_destroy(&buf);

    /* 12. Object / Array mismatch ({] and [}) */
    ASSERT_TRUE(arcx_json_buffer_init(&buf, 32u, 4096u, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_writer_create_buffer(&buf, 0u, &w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_begin_object(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_end_array(w, &err) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(err != NULL && arcx_error_get_category(err) == ARCX_ERR_INVALID_ARGUMENT);
    arcx_error_free(err);
    err = NULL;
    ASSERT_TRUE(arcx_json_writer_has_error(w) == 1);
    arcx_json_writer_destroy(w);
    arcx_json_buffer_destroy(&buf);

    ASSERT_TRUE(arcx_json_buffer_init(&buf, 32u, 4096u, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_writer_create_buffer(&buf, 0u, &w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_begin_array(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_end_object(w, NULL) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(arcx_json_writer_has_error(w) == 1);
    arcx_json_writer_destroy(w);
    arcx_json_buffer_destroy(&buf);

    /* 13. Object missing value */
    ASSERT_TRUE(arcx_json_buffer_init(&buf, 32u, 4096u, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_writer_create_buffer(&buf, 0u, &w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_begin_object(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_key(w, "a", NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_end_object(w, &err) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(err != NULL && arcx_error_get_category(err) == ARCX_ERR_INVALID_ARGUMENT);
    arcx_error_free(err);
    err = NULL;
    ASSERT_TRUE(arcx_json_writer_has_error(w) == 1);
    arcx_json_writer_destroy(w);
    arcx_json_buffer_destroy(&buf);

    /* Key twice without value, and value in Object without key */
    ASSERT_TRUE(arcx_json_buffer_init(&buf, 32u, 4096u, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_writer_create_buffer(&buf, 0u, &w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_begin_object(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_int64(w, 42, NULL) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(arcx_json_writer_has_error(w) == 1);
    arcx_json_writer_destroy(w);
    arcx_json_buffer_destroy(&buf);

    /* 14. Duplicate end container */
    ASSERT_TRUE(arcx_json_buffer_init(&buf, 32u, 4096u, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_writer_create_buffer(&buf, 0u, &w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_begin_object(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_end_object(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_end_object(w, NULL) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(arcx_json_writer_has_error(w) == 1);
    arcx_json_writer_destroy(w);
    arcx_json_buffer_destroy(&buf);
}

static void test_15_16_17_18_sink_buffer_oom(void) {
    arcx_error *err = NULL;

    /* 15. Sink write failure must stick & never re-invoke failed sink */
    test_short_sink s15 = { NULL, 0u, 0u, 0u, 0u, 1u, 0, 0 };
    arcx_json_writer *w = NULL;
    ASSERT_TRUE(arcx_json_writer_create_callback(test_sink_cb, &s15, 0u, &w, NULL) == ARCX_STATUS_OK);
    /* Write enough bytes to exceed 256B stage buffer or flush in finish() */
    char long_str[300];
    memset(long_str, 'x', sizeof(long_str));
    ASSERT_TRUE(arcx_json_begin_object(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_key(w, "big", NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_string_n(w, long_str, sizeof(long_str), &err) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(err != NULL && arcx_error_get_category(err) == ARCX_ERR_IO);
    arcx_error_free(err);
    err = NULL;
    size_t failed_calls = s15.call_count;
    ASSERT_TRUE(failed_calls == 1u);
    /* Subsequent calls must NOT call the failed sink again */
    ASSERT_TRUE(arcx_json_end_object(w, NULL) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(arcx_json_writer_finish(w, NULL) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(s15.call_count == failed_calls);
    arcx_json_writer_destroy(w);
    free(s15.data);

    /* 16. Sink short writes (1 byte per callback call) + 0-progress + overrun */
    test_short_sink s16 = { NULL, 0u, 0u, 1u, 0u, 0u, 0, 0 };
    ASSERT_TRUE(arcx_json_writer_create_callback(test_sink_cb, &s16, 0u, &w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_begin_object(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_key(w, "chunked", NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_string_n(w, long_str, sizeof(long_str), NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_end_object(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_writer_finish(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(s16.call_count == s16.len);
    ASSERT_TRUE(s16.len > 300u);
    arcx_json_writer_destroy(w);
    free(s16.data);

    /* 16b. 0-progress sink must fail closed cleanly (no infinite loop) */
    test_short_sink s0 = { NULL, 0u, 0u, 0u, 0u, 0u, 1, 0 };
    ASSERT_TRUE(arcx_json_writer_create_callback(test_sink_cb, &s0, 0u, &w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_begin_object(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_end_object(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_writer_finish(w, &err) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(err != NULL && arcx_error_get_category(err) == ARCX_ERR_IO);
    arcx_error_free(err);
    err = NULL;
    ASSERT_TRUE(s0.call_count == 1u);
    arcx_json_writer_destroy(w);
    free(s0.data);

    /* 16c. Overrun sink must fail closed cleanly */
    test_short_sink s_over = { NULL, 0u, 0u, 0u, 0u, 0u, 0, 1 };
    ASSERT_TRUE(arcx_json_writer_create_callback(test_sink_cb, &s_over, 0u, &w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_begin_object(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_end_object(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_writer_finish(w, &err) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(err != NULL && arcx_error_get_category(err) == ARCX_ERR_INTERNAL);
    arcx_error_free(err);
    err = NULL;
    arcx_json_writer_destroy(w);
    free(s_over.data);

    /* 17. Buffer capacity exhaustion MUST report ARCX_ERR_RESOURCE_LIMIT (not ARCX_ERR_IO) */
    arcx_json_buffer small_buf;
    ASSERT_TRUE(arcx_json_buffer_init(&small_buf, 8u, 16u, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_writer_create_buffer(&small_buf, 0u, &w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_begin_object(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_key(w, "key_over_16_bytes", NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_string_n(w, long_str, sizeof(long_str), &err) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(err != NULL && arcx_error_get_category(err) == ARCX_ERR_RESOURCE_LIMIT);
    arcx_error_free(err);
    err = NULL;
    ASSERT_TRUE(arcx_json_writer_has_error(w) == 1);
    ASSERT_TRUE(arcx_json_writer_get_state(w) == ARCX_JSON_DOC_ERROR);
    ASSERT_TRUE(small_buf.len <= 16u);
    /* Permanent sink failure on buffer cannot be cleared by reset() */
    ASSERT_TRUE(arcx_json_writer_reset(w, &err) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(err != NULL && arcx_error_get_category(err) == ARCX_ERR_IO);
    arcx_error_free(err);
    err = NULL;
    arcx_json_writer_destroy(w);
    arcx_json_buffer_destroy(&small_buf);

    /* 18. OOM fault injection across every allocation point (writer + buffer grow) -> ARCX_ERR_INTERNAL */
    test_oom_state oom = { 0u, 0u };
    arcx_json_alloc_hooks hooks = { test_oom_alloc, test_oom_realloc, test_oom_free, &oom };
    for (size_t fail_pt = 1u; fail_pt <= 12u; ++fail_pt) {
        oom.alloc_calls = 0u;
        oom.fail_at = fail_pt;
        arcx_json_set_alloc_hooks_for_test(&hooks);

        arcx_json_buffer oom_buf;
        memset(&oom_buf, 0, sizeof(oom_buf));
        arcx_json_writer *ow = NULL;
        arcx_error *oom_err = NULL;
        arcx_result_status st = arcx_json_buffer_init(&oom_buf, 4u, 4096u, &oom_err);
        if (st == ARCX_STATUS_OK) {
            st = arcx_json_writer_create_buffer(&oom_buf, 0u, &ow, &oom_err);
        }
        if (st == ARCX_STATUS_OK) {
            st = arcx_json_begin_object(ow, &oom_err);
        }
        if (st == ARCX_STATUS_OK) {
            st = arcx_json_write_key(ow, "payload", &oom_err);
        }
        if (st == ARCX_STATUS_OK) {
            st = arcx_json_write_string_n(ow, long_str, sizeof(long_str), &oom_err);
        }
        if (st == ARCX_STATUS_OK) {
            st = arcx_json_end_object(ow, &oom_err);
        }
        if (st == ARCX_STATUS_OK) {
            st = arcx_json_writer_finish(ow, &oom_err);
        }
        if (st != ARCX_STATUS_OK) {
            ASSERT_TRUE(oom_err != NULL && arcx_error_get_category(oom_err) == ARCX_ERR_INTERNAL);
            arcx_error_free(oom_err);
            oom_err = NULL;
            if (ow != NULL) {
                ASSERT_TRUE(arcx_json_writer_has_error(ow) == 1);
                ASSERT_TRUE(arcx_json_writer_reset(ow, &oom_err) == ARCX_STATUS_ERROR);
                ASSERT_TRUE(oom_err != NULL);
                arcx_error_free(oom_err);
                oom_err = NULL;
            }
        }
        /* Must either fail cleanly on early points or finish cleanly once fail_pt > total allocs */
        arcx_json_writer_destroy(ow);
        arcx_json_buffer_destroy(&oom_buf);
        arcx_json_set_alloc_hooks_for_test(NULL);
        if (st == ARCX_STATUS_OK && fail_pt > oom.alloc_calls) {
            break;
        }
    }
}

static void test_19_20_and_envelope(void) {
    /* 19. JsonPath raw non-UTF-8 POSIX path & valid UTF-8 path via P1-02B path engine */
    const uint8_t raw_posix[] = { 'd', 'i', 'r', '/', 0xFFu, 0x01u, 'n', 'a', 'm', 'e', '.', 't', 'x', 't' };
    arcx_path_input in_raw;
    arcx_path_input_init(&in_raw, raw_posix, sizeof(raw_posix), 0u);
    arcx_prepared_path *pp_raw = NULL;
    arcx_error *err = NULL;
    ASSERT_TRUE(arcx_prepared_path_create(&in_raw, ARCX_PATH_POLICY_POSIX_BYTES, NULL, &pp_raw, &err) == ARCX_STATUS_OK);
    arcx_path_view v_raw = arcx_prepared_path_as_view(pp_raw);
    ASSERT_TRUE(v_raw.encoding == ARCX_PATH_ENC_RAW_POSIX);

    const uint8_t utf8_p[] = "sub/\xE4\xB8\xAD\xE6\x96\x87.txt";
    arcx_path_input in_u8;
    arcx_path_input_init(&in_u8, utf8_p, sizeof(utf8_p) - 1u, 0u);
    arcx_prepared_path *pp_u8 = NULL;
    ASSERT_TRUE(arcx_prepared_path_create(&in_u8, ARCX_PATH_POLICY_POSIX_BYTES, NULL, &pp_u8, &err) == ARCX_STATUS_OK);
    arcx_path_view v_u8 = arcx_prepared_path_as_view(pp_u8);
    ASSERT_TRUE(v_u8.encoding == ARCX_PATH_ENC_UTF8);

    /* Verify spoofed path_view (encoding=UTF8 with raw non-UTF-8 bytes) is REJECTED */
    arcx_path_view spoof_bad = { raw_posix, sizeof(raw_posix), ARCX_PATH_ENC_UTF8, "dir/fake.txt" };
    arcx_json_buffer tmp_buf;
    ASSERT_TRUE(arcx_json_buffer_init(&tmp_buf, 64u, 4096u, NULL) == ARCX_STATUS_OK);
    arcx_json_writer *w_spoof = NULL;
    ASSERT_TRUE(arcx_json_writer_create_buffer(&tmp_buf, 0u, &w_spoof, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_path_view(w_spoof, &spoof_bad, &err) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(err != NULL && arcx_error_get_category(err) == ARCX_ERR_INVALID_ARGUMENT);
    arcx_error_free(err);
    err = NULL;
    arcx_json_writer_destroy(w_spoof);
    arcx_json_buffer_destroy(&tmp_buf);

    /* Unified Envelope with warning + error + RAW_POSIX JsonPath */
    arcx_error *sample_err = arcx_error_create(
        ARCX_ERR_SECURITY_REJECTED,
        1206,
        ARCX_OS_ERR_DOMAIN_NONE,
        0,
        "EXTRACTING_TO_STAGE",
        "path_engine",
        "Rejected invalid UTF-8 entry",
        ""
    );
    ASSERT_TRUE(sample_err != NULL);

    arcx_json_warning_item warn_item = {
        "WARN_RAW_POSIX_PATH",
        "Preserved lossless raw_hex for non-UTF-8 POSIX path",
        &v_raw
    };
    arcx_json_error_item err_item = {
        sample_err,
        NULL,
        "ERR_INVALID_UTF8",
        NULL,
        NULL,
        "libarchive",
        "tar_pax",
        0,
        &v_u8
    };

    arcx_json_buffer env_buf;
    ASSERT_TRUE(arcx_json_buffer_init(&env_buf, 128u, ARCX_JSON_DEFAULT_MAX_BUF, NULL) == ARCX_STATUS_OK);
    arcx_json_writer *w = NULL;
    ASSERT_TRUE(arcx_json_writer_create_buffer(&env_buf, 0u, &w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_envelope_begin_data(w, "extract", ARCX_STATUS_PARTIAL_SUCCESS, 12, &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_key(w, "raw_path_sample", &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_path_view(w, &v_raw, &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_envelope_end(w, &warn_item, 1u, &err_item, 1u, &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(strstr(env_buf.data, "6469722fff016e616d652e747874") != NULL);
    ASSERT_TRUE(strstr(env_buf.data, "\"encoding\":\"RAW_POSIX\"") != NULL);
    ASSERT_TRUE(strstr(env_buf.data, "\"encoding\":\"UTF8\",\"raw_hex\":null") != NULL);

    /* 20. Multi-document check: 2nd document WITHOUT reset() MUST be rejected */
    ASSERT_TRUE(arcx_json_begin_object(w, &err) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(err != NULL && arcx_error_get_category(err) == ARCX_ERR_INVALID_ARGUMENT);
    arcx_error_free(err);
    err = NULL;
    ASSERT_TRUE(arcx_json_writer_has_error(w) == 1);

    /* Explicit reset() restores writer & clears owned buffer for 2nd standalone document */
    ASSERT_TRUE(arcx_json_writer_reset(w, &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_writer_has_error(w) == 0);
    ASSERT_TRUE(env_buf.len == 0u);
    ASSERT_TRUE(arcx_json_begin_array(w, &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_int64(w, 7, &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_end_array(w, &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_writer_finish(w, &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(strcmp(env_buf.data, "[7]") == 0);

    arcx_json_writer_destroy(w);
    arcx_json_buffer_destroy(&env_buf);
    arcx_error_free(sample_err);
    arcx_prepared_path_destroy(pp_raw);
    arcx_prepared_path_destroy(pp_u8);
}

static void test_lifecycle_reset_and_finish_contracts(void) {
    arcx_error *err = NULL;
    char long_str[300];
    memset(long_str, 'z', sizeof(long_str));

    /* L1. Sink fails on 1st call -> reset() rejected -> writes/finish never call sink again */
    test_short_sink l1 = { NULL, 0u, 0u, 0u, 0u, 1u, 0, 0 };
    arcx_json_writer *w = NULL;
    ASSERT_TRUE(arcx_json_writer_create_callback(test_sink_cb, &l1, 0u, &w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_begin_object(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_key(w, "a", NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_string_n(w, long_str, sizeof(long_str), &err) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(err != NULL && arcx_error_get_category(err) == ARCX_ERR_IO);
    arcx_error_free(err);
    err = NULL;
    ASSERT_TRUE(l1.call_count == 1u);
    ASSERT_TRUE(arcx_json_writer_has_error(w) == 1);
    ASSERT_TRUE(arcx_json_writer_get_state(w) == ARCX_JSON_DOC_ERROR);

    ASSERT_TRUE(arcx_json_writer_reset(w, &err) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(err != NULL && arcx_error_get_category(err) == ARCX_ERR_IO);
    arcx_error_free(err);
    err = NULL;
    ASSERT_TRUE(arcx_json_writer_has_error(w) == 1);
    ASSERT_TRUE(arcx_json_writer_get_state(w) == ARCX_JSON_DOC_ERROR);
    ASSERT_TRUE(arcx_json_begin_array(w, &err) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(err != NULL && arcx_error_get_category(err) == ARCX_ERR_INVALID_ARGUMENT);
    arcx_error_free(err);
    err = NULL;
    ASSERT_TRUE(arcx_json_writer_finish(w, &err) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(err != NULL && arcx_error_get_category(err) == ARCX_ERR_INVALID_ARGUMENT);
    arcx_error_free(err);
    err = NULL;
    ASSERT_TRUE(l1.call_count == 1u);
    arcx_json_writer_destroy(w);
    free(l1.data);

    /* L2. Sink succeeds with short write of partial bytes, then fails -> reset/write cannot invoke sink */
    test_short_sink l2 = { NULL, 0u, 0u, 5u, 0u, 2u, 0, 0 };
    ASSERT_TRUE(arcx_json_writer_create_callback(test_sink_cb, &l2, 0u, &w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_begin_object(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_key(w, "a", NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_string_n(w, long_str, sizeof(long_str), &err) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(err != NULL && arcx_error_get_category(err) == ARCX_ERR_IO);
    arcx_error_free(err);
    err = NULL;
    ASSERT_TRUE(l2.call_count == 2u);
    ASSERT_TRUE(l2.len == 5u);
    ASSERT_TRUE(arcx_json_writer_has_error(w) == 1);
    ASSERT_TRUE(arcx_json_writer_get_state(w) == ARCX_JSON_DOC_ERROR);

    ASSERT_TRUE(arcx_json_writer_reset(w, &err) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(err != NULL && arcx_error_get_category(err) == ARCX_ERR_IO);
    arcx_error_free(err);
    err = NULL;
    ASSERT_TRUE(arcx_json_begin_object(w, NULL) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(arcx_json_writer_finish(w, NULL) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(l2.call_count == 2u);
    ASSERT_TRUE(l2.len == 5u);
    arcx_json_writer_destroy(w);
    free(l2.data);

    /* L3. Callback writer with uncommitted staging data ONLY -> reset discards staging with 0 external output */
    test_short_sink l3 = { NULL, 0u, 0u, 0u, 0u, 0u, 0, 0 };
    ASSERT_TRUE(arcx_json_writer_create_callback(test_sink_cb, &l3, 0u, &w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_begin_object(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_key(w, "draft", NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_int64(w, 123, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(l3.call_count == 0u && l3.data == NULL);

    ASSERT_TRUE(arcx_json_writer_reset(w, &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(err == NULL);
    ASSERT_TRUE(l3.call_count == 0u && l3.data == NULL);
    ASSERT_TRUE(arcx_json_writer_get_state(w) == ARCX_JSON_DOC_INITIAL);
    ASSERT_TRUE(arcx_json_writer_get_depth(w) == 0u);
    ASSERT_TRUE(arcx_json_writer_has_error(w) == 0);

    ASSERT_TRUE(arcx_json_begin_array(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_int64(w, 42, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_end_array(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_writer_finish(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(l3.call_count == 1u);
    ASSERT_TRUE(l3.len == 4u && strcmp(l3.data, "[42]") == 0);
    arcx_json_writer_destroy(w);
    free(l3.data);

    /* L4. Callback writer after successful finish -> reset rejected, cannot emit second unseparated JSON */
    test_short_sink l4 = { NULL, 0u, 0u, 0u, 0u, 0u, 0, 0 };
    ASSERT_TRUE(arcx_json_writer_create_callback(test_sink_cb, &l4, 0u, &w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_begin_object(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_end_object(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_writer_finish(w, &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(err == NULL);
    ASSERT_TRUE(l4.call_count == 1u && strcmp(l4.data, "{}") == 0);

    /* L6a. Repeated finish() on completed Callback writer is idempotent no-op with 0 extra sink calls */
    ASSERT_TRUE(arcx_json_writer_finish(w, &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(err == NULL);
    ASSERT_TRUE(l4.call_count == 1u && strcmp(l4.data, "{}") == 0);
    ASSERT_TRUE(arcx_json_writer_has_error(w) == 0);

    ASSERT_TRUE(arcx_json_writer_reset(w, &err) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(err != NULL && arcx_error_get_category(err) == ARCX_ERR_INVALID_ARGUMENT);
    arcx_error_free(err);
    err = NULL;
    ASSERT_TRUE(arcx_json_writer_has_error(w) == 1);
    ASSERT_TRUE(arcx_json_writer_get_state(w) == ARCX_JSON_DOC_ERROR);
    ASSERT_TRUE(arcx_json_begin_array(w, NULL) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(arcx_json_write_int64(w, 99, NULL) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(arcx_json_writer_finish(w, NULL) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(l4.call_count == 1u && l4.len == 2u && strcmp(l4.data, "{}") == 0);
    arcx_json_writer_destroy(w);
    free(l4.data);

    /* L5 & L6b. Buffer writer finish -> repeated finish (idempotent) -> reset -> second independent JSON */
    arcx_json_buffer l5_buf;
    ASSERT_TRUE(arcx_json_buffer_init(&l5_buf, 16u, 4096u, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_writer_create_buffer(&l5_buf, 0u, &w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_begin_object(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_key(w, "doc", NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_int64(w, 1, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_end_object(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_writer_finish(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(strcmp(l5_buf.data, "{\"doc\":1}") == 0);
    ASSERT_TRUE(arcx_json_writer_finish(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(strcmp(l5_buf.data, "{\"doc\":1}") == 0);
    ASSERT_TRUE(arcx_json_writer_reset(w, &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(err == NULL && l5_buf.len == 0u && l5_buf.data[0] == '\0');
    ASSERT_TRUE(arcx_json_writer_get_state(w) == ARCX_JSON_DOC_INITIAL);
    ASSERT_TRUE(arcx_json_begin_object(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_key(w, "doc", NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_int64(w, 2, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_end_object(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_writer_finish(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(strcmp(l5_buf.data, "{\"doc\":2}") == 0);

    /* L6c. Incomplete / initial finish() fails & puts writer in sticky ERROR */
    ASSERT_TRUE(arcx_json_writer_reset(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_writer_finish(w, &err) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(err != NULL && arcx_error_get_category(err) == ARCX_ERR_INVALID_ARGUMENT);
    arcx_error_free(err);
    err = NULL;
    ASSERT_TRUE(arcx_json_writer_get_state(w) == ARCX_JSON_DOC_ERROR);
    ASSERT_TRUE(arcx_json_writer_finish(w, &err) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(err != NULL && arcx_error_get_category(err) == ARCX_ERR_INVALID_ARGUMENT);
    arcx_error_free(err);
    err = NULL;

    arcx_json_writer_destroy(w);
    arcx_json_buffer_destroy(&l5_buf);
}

static void test_envelope_state_validation(void) {
    arcx_error *err = NULL;
    arcx_json_buffer b;
    arcx_json_writer *w = NULL;

    /* E1. envelope_end() on empty writer without envelope_begin_data() fails with 0 output */
    ASSERT_TRUE(arcx_json_buffer_init(&b, 64u, 4096u, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_writer_create_buffer(&b, 0u, &w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_envelope_end(w, NULL, 0u, NULL, 0u, &err) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(err != NULL && arcx_error_get_category(err) == ARCX_ERR_INVALID_ARGUMENT);
    arcx_error_free(err);
    err = NULL;
    ASSERT_TRUE(b.len == 0u && arcx_json_writer_has_error(w) == 1);
    arcx_json_writer_destroy(w);
    arcx_json_buffer_destroy(&b);

    /* E2. envelope_end() inside arbitrary non-envelope object fails */
    ASSERT_TRUE(arcx_json_buffer_init(&b, 64u, 4096u, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_writer_create_buffer(&b, 0u, &w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_begin_object(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_key(w, "a", NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_begin_object(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_envelope_end(w, NULL, 0u, NULL, 0u, &err) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(err != NULL && arcx_error_get_category(err) == ARCX_ERR_INVALID_ARGUMENT);
    arcx_error_free(err);
    err = NULL;
    ASSERT_TRUE(b.len == 0u && arcx_json_writer_get_state(w) == ARCX_JSON_DOC_ERROR);
    arcx_json_writer_destroy(w);
    arcx_json_buffer_destroy(&b);

    /* E3. Unclosed nested container inside data rejected by envelope_end() */
    ASSERT_TRUE(arcx_json_buffer_init(&b, 64u, 4096u, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_writer_create_buffer(&b, 0u, &w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_envelope_begin_data(w, "doctor", ARCX_STATUS_OK, 0, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_key(w, "nested", NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_begin_array(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_envelope_end(w, NULL, 0u, NULL, 0u, &err) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(err != NULL && arcx_error_get_category(err) == ARCX_ERR_INVALID_ARGUMENT);
    arcx_error_free(err);
    err = NULL;
    ASSERT_TRUE(arcx_json_writer_get_state(w) == ARCX_JSON_DOC_ERROR);
    arcx_json_writer_destroy(w);
    arcx_json_buffer_destroy(&b);

    /* E4. Dangling key in data rejected by envelope_end() */
    ASSERT_TRUE(arcx_json_buffer_init(&b, 64u, 4096u, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_writer_create_buffer(&b, 0u, &w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_envelope_begin_data(w, "doctor", ARCX_STATUS_OK, 0, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_key(w, "dangling", NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_envelope_end(w, NULL, 0u, NULL, 0u, &err) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(err != NULL && arcx_error_get_category(err) == ARCX_ERR_INVALID_ARGUMENT);
    arcx_error_free(err);
    err = NULL;
    ASSERT_TRUE(arcx_json_writer_get_state(w) == ARCX_JSON_DOC_ERROR);
    arcx_json_writer_destroy(w);
    arcx_json_buffer_destroy(&b);

    /* E5. Manual early end_object() closing data + reopening another object fails envelope_end() */
    ASSERT_TRUE(arcx_json_buffer_init(&b, 64u, 4096u, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_writer_create_buffer(&b, 0u, &w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_envelope_begin_data(w, "doctor", ARCX_STATUS_OK, 0, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_end_object(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_key(w, "rogue", NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_begin_object(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_envelope_end(w, NULL, 0u, NULL, 0u, &err) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(err != NULL && arcx_error_get_category(err) == ARCX_ERR_INVALID_ARGUMENT);
    arcx_error_free(err);
    err = NULL;
    ASSERT_TRUE(arcx_json_writer_get_state(w) == ARCX_JSON_DOC_ERROR);
    arcx_json_writer_destroy(w);
    arcx_json_buffer_destroy(&b);

    /* E6. Duplicate envelope_end() fails */
    ASSERT_TRUE(arcx_json_buffer_init(&b, 64u, 4096u, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_writer_create_buffer(&b, 0u, &w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_envelope_begin_data(w, "doctor", ARCX_STATUS_OK, 0, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_envelope_end(w, NULL, 0u, NULL, 0u, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_envelope_end(w, NULL, 0u, NULL, 0u, &err) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(err != NULL && arcx_error_get_category(err) == ARCX_ERR_INVALID_ARGUMENT);
    arcx_error_free(err);
    err = NULL;
    arcx_json_writer_destroy(w);
    arcx_json_buffer_destroy(&b);
}

static void assert_buffer_create_rejected(
    arcx_json_buffer *buf,
    const char *expected_bytes,
    size_t expected_cmp_len
) {
    arcx_json_buffer snap = *buf;
    arcx_error *err = NULL;
    arcx_json_writer *sentinel = (arcx_json_writer *)(uintptr_t)0x1u;
    ASSERT_TRUE(arcx_json_writer_create_buffer(buf, 0u, &sentinel, &err) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(sentinel == NULL);
    ASSERT_TRUE(err != NULL && arcx_error_get_category(err) == ARCX_ERR_INVALID_ARGUMENT);
    arcx_error_free(err);
    ASSERT_TRUE(buf->data == snap.data);
    ASSERT_TRUE(buf->len == snap.len);
    ASSERT_TRUE(buf->capacity == snap.capacity);
    ASSERT_TRUE(buf->max_capacity == snap.max_capacity);
    if (expected_bytes != NULL && expected_cmp_len > 0u) {
        ASSERT_TRUE(memcmp(buf->data, expected_bytes, expected_cmp_len) == 0);
    }
}

static void test_buffer_preconditions_B1_to_B10(void) {
    arcx_error *err = NULL;
    arcx_json_writer *w = NULL;

    /* B1: Properly initialized empty buffer with initial_capacity > 0 */
    arcx_json_buffer b1;
    ASSERT_TRUE(arcx_json_buffer_init(&b1, 32u, 4096u, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_writer_create_buffer(&b1, 0u, &w, &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(w != NULL && err == NULL);
    ASSERT_TRUE(arcx_json_begin_object(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_end_object(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_writer_finish(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(strcmp(b1.data, "{}") == 0);
    arcx_json_writer_destroy(w);
    w = NULL;

    /* B3 (+ B9 + B10): Buffer already containing valid JSON -> MUST reject without modifying buffer */
    assert_buffer_create_rejected(&b1, "{}", 3u);
    arcx_json_buffer_destroy(&b1);

    /* B2: Properly initialized empty buffer with initial_capacity == 0 (data == NULL) */
    arcx_json_buffer b2;
    ASSERT_TRUE(arcx_json_buffer_init(&b2, 0u, 4096u, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(b2.capacity == 0u && b2.data == NULL && b2.len == 0u);
    ASSERT_TRUE(arcx_json_writer_create_buffer(&b2, 0u, &w, &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(w != NULL && err == NULL);
    ASSERT_TRUE(arcx_json_begin_array(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_int64(w, 7, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_end_array(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_writer_finish(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(strcmp(b2.data, "[7]") == 0);
    arcx_json_writer_destroy(w);
    arcx_json_buffer_destroy(&b2);

    /* B4 (+ B9 + B10): Buffer containing arbitrary plain text -> MUST reject & leave intact */
    arcx_json_buffer b4;
    ASSERT_TRUE(arcx_json_buffer_init(&b4, 32u, 4096u, NULL) == ARCX_STATUS_OK);
    memcpy(b4.data, "existing text", 14u);
    b4.len = 13u;
    assert_buffer_create_rejected(&b4, "existing text", 14u);

    /* B4b: Capacity > 0 with dirty non-NUL data[0] even when len == 0 */
    b4.len = 0u;
    assert_buffer_create_rejected(&b4, "existing text", 14u);
    arcx_json_buffer_destroy(&b4);

    /* B5 (+ B9 + B10): len > capacity */
    char raw_mem[16];
    memset(raw_mem, 'A', sizeof(raw_mem));
    raw_mem[0] = '\0';
    arcx_json_buffer b5 = { raw_mem, 20u, 15u, 64u };
    assert_buffer_create_rejected(&b5, raw_mem, sizeof(raw_mem));

    /* B6 (+ B9 + B10): capacity > max_capacity */
    arcx_json_buffer b6 = { raw_mem, 0u, 15u, 8u };
    assert_buffer_create_rejected(&b6, raw_mem, sizeof(raw_mem));

    /* B7 (+ B9 + B10): capacity == 0 && data != NULL */
    arcx_json_buffer b7 = { raw_mem, 0u, 0u, 64u };
    assert_buffer_create_rejected(&b7, raw_mem, sizeof(raw_mem));

    /* B8 (+ B9 + B10): capacity > 0 && data == NULL */
    arcx_json_buffer b8 = { NULL, 0u, 16u, 64u };
    assert_buffer_create_rejected(&b8, NULL, 0u);

    /* Extra invalid bounds: zero-initialized uninitialized buffer & NULL buffer */
    arcx_json_buffer b_uninit;
    memset(&b_uninit, 0, sizeof(b_uninit));
    assert_buffer_create_rejected(&b_uninit, NULL, 0u);
    arcx_json_writer *sentinel = (arcx_json_writer *)(uintptr_t)0x1u;
    ASSERT_TRUE(arcx_json_writer_create_buffer(NULL, 0u, &sentinel, &err) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(sentinel == NULL);
    ASSERT_TRUE(err != NULL && arcx_error_get_category(err) == ARCX_ERR_INVALID_ARGUMENT);
    arcx_error_free(err);
}

/* --------------------- Fixture Emission Mode for Python Strict Parser --------------------- */

static void write_fixture_file(const char *dir, const char *name, const char *data, size_t len) {
    char path[512];
    int n = snprintf(path, sizeof(path), "%s/%s", dir, name);
    ASSERT_TRUE(n > 0 && (size_t)n < sizeof(path));
    FILE *fp = NULL;
#if defined(_MSC_VER)
    if (fopen_s(&fp, path, "wb") != 0) {
        fp = NULL;
    }
#else
    fp = fopen(path, "wb");
#endif
    ASSERT_TRUE(fp != NULL);
    if (len > 0u) {
        ASSERT_TRUE(fwrite(data, 1u, len, fp) == len);
    }
    ASSERT_TRUE(fclose(fp) == 0);
}

static int emit_fixtures(const char *out_dir) {
    arcx_json_buffer buf;
    arcx_json_writer *w = NULL;

    /* Fixture 1: controls, NUL, quotes, CJK, emoji, numbers */
    ASSERT_TRUE(arcx_json_buffer_init(&buf, 256u, ARCX_JSON_DEFAULT_MAX_BUF, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_writer_create_buffer(&buf, 0u, &w, NULL) == ARCX_STATUS_OK);
    char all_ctrl[32];
    for (size_t i = 0u; i < 32u; ++i) {
        all_ctrl[i] = (char)i;
    }
    const char nul_val[7] = { 'a', 'b', 'c', '\0', 'd', 'e', 'f' };
    ASSERT_TRUE(arcx_json_begin_object(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_key(w, "empty", NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_string_n(w, "", 0u, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_key(w, "qbs", NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_string(w, "a\"b\\c", NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_key(w, "ctrl", NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_string_n(w, all_ctrl, sizeof(all_ctrl), NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_key(w, "nul", NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_string_n(w, nul_val, sizeof(nul_val), NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_key(w, "cjk", NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_string(w, "\xE4\xB8\xAD\xE6\x96\x87\xE6\xB5\x8B\xE8\xAF\x95", NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_key(w, "emoji", NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_string(w, "\xF0\x9F\x93\xA6\xF0\x9F\x94\x92\xF0\x9F\x9A\x80", NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_key(w, "i64_min", NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_int64(w, INT64_MIN, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_key(w, "u64_max", NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_uint64(w, UINT64_MAX, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_key(w, "flags", NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_begin_array(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_bool(w, 1, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_bool(w, 0, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_null(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_end_array(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_end_object(w, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_writer_finish(w, NULL) == ARCX_STATUS_OK);
    write_fixture_file(out_dir, "valid_scalars.json", buf.data, buf.len);

    /* Fixture 2: Envelope with RAW_POSIX + UTF8 JsonPaths */
    ASSERT_TRUE(arcx_json_writer_reset(w, NULL) == ARCX_STATUS_OK);
    const uint8_t raw_posix[] = { 'd', 'i', 'r', '/', 0xFFu, 0x01u, 'n', 'a', 'm', 'e', '.', 't', 'x', 't' };
    arcx_path_input in_raw;
    arcx_path_input_init(&in_raw, raw_posix, sizeof(raw_posix), 0u);
    arcx_prepared_path *pp_raw = NULL;
    ASSERT_TRUE(arcx_prepared_path_create(&in_raw, ARCX_PATH_POLICY_POSIX_BYTES, NULL, &pp_raw, NULL) == ARCX_STATUS_OK);
    arcx_path_view v_raw = arcx_prepared_path_as_view(pp_raw);

    const uint8_t utf8_p[] = "sub/\xE4\xB8\xAD\xE6\x96\x87.txt";
    arcx_path_input in_u8;
    arcx_path_input_init(&in_u8, utf8_p, sizeof(utf8_p) - 1u, 0u);
    arcx_prepared_path *pp_u8 = NULL;
    ASSERT_TRUE(arcx_prepared_path_create(&in_u8, ARCX_PATH_POLICY_POSIX_BYTES, NULL, &pp_u8, NULL) == ARCX_STATUS_OK);
    arcx_path_view v_u8 = arcx_prepared_path_as_view(pp_u8);

    arcx_error *sample_err = arcx_error_create(
        ARCX_ERR_SECURITY_REJECTED, 1206, ARCX_OS_ERR_DOMAIN_NONE, 0,
        "EXTRACTING_TO_STAGE", "path_engine", "Invalid UTF-8 rejected", ""
    );
    arcx_json_warning_item warn_item = { "WARN_RAW_POSIX_PATH", "Lossless raw_hex", &v_raw };
    arcx_json_error_item err_item = {
        sample_err, NULL, "ERR_INVALID_UTF8", NULL, NULL, "libarchive", "tar_pax", 0, &v_u8
    };
    ASSERT_TRUE(arcx_json_envelope_begin_data(w, "extract", ARCX_STATUS_PARTIAL_SUCCESS, 12, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_key(w, "raw_path", NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_path_view(w, &v_raw, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_key(w, "utf8_path", NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_path_view(w, &v_u8, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_envelope_end(w, &warn_item, 1u, &err_item, 1u, NULL) == ARCX_STATUS_OK);
    write_fixture_file(out_dir, "valid_envelope.json", buf.data, buf.len);

    /* Fixture 3: Partial failing sink produces failed incomplete output (for negative check) */
    arcx_json_writer *w_bad = NULL;
    arcx_json_buffer bad_buf;
    ASSERT_TRUE(arcx_json_buffer_init(&bad_buf, 16u, 32u, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_writer_create_buffer(&bad_buf, 0u, &w_bad, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_begin_object(w_bad, NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_key(w_bad, "k", NULL) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_json_write_string_n(w_bad, "\xFF", 1u, NULL) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(arcx_json_end_object(w_bad, NULL) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(arcx_json_writer_finish(w_bad, NULL) == ARCX_STATUS_ERROR);
    write_fixture_file(out_dir, "invalid_partial.txt", bad_buf.data ? bad_buf.data : "", bad_buf.len);

    arcx_json_writer_destroy(w_bad);
    arcx_json_buffer_destroy(&bad_buf);
    arcx_error_free(sample_err);
    arcx_prepared_path_destroy(pp_raw);
    arcx_prepared_path_destroy(pp_u8);
    arcx_json_writer_destroy(w);
    arcx_json_buffer_destroy(&buf);
    return 0;
}

int main(int argc, char **argv) {
    if (argc == 3 && strcmp(argv[1], "--emit-fixtures") == 0) {
        return emit_fixtures(argv[2]);
    }
    test_01_02_03_04_strings_and_escapes();
    test_05_06_cjk_emoji_and_numbers();
    test_07_08_09_10_invalid_utf8();
    test_11_12_13_14_structural_state_machine();
    test_15_16_17_18_sink_buffer_oom();
    test_19_20_and_envelope();
    test_lifecycle_reset_and_finish_contracts();
    test_envelope_state_validation();
    test_buffer_preconditions_B1_to_B10();
    printf("[Unit P1-05] test_json_writer PASS (20+ cases + lifecycle + envelope + B1-B10)\n");
    return 0;
}
