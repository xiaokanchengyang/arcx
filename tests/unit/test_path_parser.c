#include "arcx/arcx.h"
#include "path/path_internal.h"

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

static void expect_reject(
    const uint8_t *raw,
    size_t len,
    uint8_t is_dir,
    arcx_path_policy pol,
    const arcx_resource_limits *limits,
    arcx_error_category expected_cat,
    int32_t expected_code
) {
    arcx_path_input in;
    arcx_path_input_init(&in, raw, len, is_dir);
    arcx_prepared_path *pp = (arcx_prepared_path *)(void *)0x1;
    arcx_error *err = (arcx_error *)(void *)0x1;
    arcx_result_status st = arcx_prepared_path_create(&in, pol, limits, &pp, &err);
    ASSERT_TRUE(st == ARCX_STATUS_ERROR);
    ASSERT_TRUE(pp == NULL);
    ASSERT_TRUE(err != NULL);
    ASSERT_TRUE(arcx_error_get_category(err) == expected_cat);
    ASSERT_TRUE(arcx_error_get_code(err) == expected_code);
    arcx_error_free(err);
}

static void expect_ok(
    const uint8_t *raw,
    size_t len,
    uint8_t is_dir,
    arcx_path_policy pol,
    arcx_path_encoding expected_enc,
    size_t expected_comps
) {
    arcx_path_input in;
    arcx_path_input_init(&in, raw, len, is_dir);
    arcx_prepared_path *pp = NULL;
    arcx_error *err = (arcx_error *)(void *)0x1;
    arcx_result_status st = arcx_prepared_path_create(&in, pol, NULL, &pp, &err);
    ASSERT_TRUE(st == ARCX_STATUS_OK);
    ASSERT_TRUE(err == NULL);
    ASSERT_TRUE(pp != NULL);
    ASSERT_TRUE(pp->comp_count == expected_comps);

    arcx_path_view view = arcx_prepared_path_as_view(pp);
    ASSERT_TRUE(view.raw_len == len);
    ASSERT_TRUE(memcmp(view.raw_bytes, raw, len) == 0);
    ASSERT_TRUE(view.encoding == expected_enc);
    ASSERT_TRUE(view.display_utf8 != NULL);
    ASSERT_TRUE(arcx_path_validate_utf8_rfc3629(
        (const uint8_t *)view.display_utf8, strlen(view.display_utf8)) == 1);

    arcx_prepared_path_destroy(pp);
}

static void test_snapshot_isolation_and_lifecycle(void) {
    uint8_t mutable_buf[32] = "dir/original.txt";
    size_t len = 16u;
    arcx_path_input in;
    arcx_path_input_init(&in, mutable_buf, len, 0u);

    arcx_prepared_path *pp = NULL;
    arcx_error *err = NULL;
    ASSERT_TRUE(arcx_prepared_path_create(&in, ARCX_PATH_POLICY_CROSS_STRICT, NULL, &pp, &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(err == NULL && pp != NULL);

    /* Mutate caller buffer AFTER create; prepared path & borrowed view must stay intact */
    memcpy(mutable_buf, "MUTATED/XXXX.txt", len);
    arcx_path_view view = arcx_prepared_path_as_view(pp);
    ASSERT_TRUE(view.raw_len == len);
    ASSERT_TRUE(memcmp(view.raw_bytes, "dir/original.txt", len) == 0);
    ASSERT_TRUE(view.raw_bytes != mutable_buf);
    ASSERT_TRUE(strcmp(view.display_utf8, "dir/original.txt") == 0);

    /* Untrusted external view display_utf8 MUST be completely ignored */
    const uint8_t real_raw[] = "sub/a\x1b[31mb.txt";
    arcx_path_view spoofed;
    spoofed.raw_bytes = real_raw;
    spoofed.raw_len = sizeof(real_raw) - 1u;
    spoofed.encoding = ARCX_PATH_ENC_UTF8;
    spoofed.display_utf8 = "SAFE_SPOOF.txt";

    arcx_path_input from_view = arcx_path_input_from_untrusted_view(&spoofed, 0u);
    arcx_prepared_path *pp2 = NULL;
    ASSERT_TRUE(arcx_prepared_path_create(&from_view, ARCX_PATH_POLICY_POSIX_BYTES, NULL, &pp2, &err) == ARCX_STATUS_OK);
    arcx_path_view trusted_view = arcx_prepared_path_as_view(pp2);
    ASSERT_TRUE(strcmp(trusted_view.display_utf8, "sub/a\\x1B[31mb.txt") == 0);
    ASSERT_TRUE(strcmp(trusted_view.display_utf8, "SAFE_SPOOF.txt") != 0);

    /* Origin encoding disambiguation: WIN32_UTF16 source keeps view.encoding == UTF8 */
    const uint8_t u16_conv[] = "win_dir/file.txt";
    arcx_path_input win_in;
    arcx_path_input_init(&win_in, u16_conv, sizeof(u16_conv) - 1u, 0u);
    win_in.source_encoding = (uint8_t)ARCX_PATH_SRC_WIN32_UTF16;
    arcx_prepared_path *pp_win = NULL;
    ASSERT_TRUE(arcx_prepared_path_create(&win_in, ARCX_PATH_POLICY_NTFS_WIN32, NULL, &pp_win, &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(pp_win->source_encoding == ARCX_PATH_SRC_WIN32_UTF16);
    ASSERT_TRUE(arcx_prepared_path_as_view(pp_win).encoding == ARCX_PATH_ENC_UTF8);

    arcx_prepared_path_destroy(pp_win);
    arcx_prepared_path_destroy(pp2);
    arcx_prepared_path_destroy(pp);
    ASSERT_TRUE(arcx_prepared_path_as_view(NULL).raw_bytes == NULL);
}

static void test_rfc3629_utf8_boundaries(void) {
    /* Valid boundary codepoints: U+0080, U+07FF, U+0800, U+D7FF, U+E000, U+10FFFF */
    const uint8_t valid_u8[] =
        "b/\xC2\x80_\xDF\xBF_\xE0\xA0\x80_\xED\x9F\xBF_\xEE\x80\x80_\xF4\x8F\xBF\xBF.txt";
    expect_ok(valid_u8, sizeof(valid_u8) - 1u, 0u, ARCX_PATH_POLICY_CROSS_STRICT, ARCX_PATH_ENC_UTF8, 2u);

    /* Malformed sequences: overlong, surrogate, >U+10FFFF, truncated, lone continuation */
    static const struct {
        const uint8_t bytes[16];
        size_t len;
    } bad_u8[] = {
        { { 'd', '/', 0xC0u, 0xAFu, 'a' }, 5u },                 /* overlong 2B */
        { { 'd', '/', 0xE0u, 0x80u, 0xAFu }, 5u },               /* overlong 3B */
        { { 'd', '/', 0xF0u, 0x80u, 0x80u, 0xAFu }, 6u },        /* overlong 4B */
        { { 'd', '/', 0xEDu, 0xA0u, 0x80u }, 5u },               /* surrogate U+D800 */
        { { 'd', '/', 0xF4u, 0x90u, 0x80u, 0x80u }, 6u },        /* > U+10FFFF */
        { { 'd', '/', 0xE2u, 0x82u }, 4u },                      /* truncated 3B */
        { { 'd', '/', 0x80u, 'x' }, 4u }                         /* lone continuation */
    };

    for (size_t i = 0u; i < sizeof(bad_u8) / sizeof(bad_u8[0]); i++) {
        ASSERT_TRUE(arcx_path_validate_utf8_rfc3629(bad_u8[i].bytes, bad_u8[i].len) == 0);
        expect_ok(bad_u8[i].bytes, bad_u8[i].len, 0u, ARCX_PATH_POLICY_POSIX_BYTES,
                  ARCX_PATH_ENC_RAW_POSIX, 2u);
        expect_reject(bad_u8[i].bytes, bad_u8[i].len, 0u, ARCX_PATH_POLICY_NTFS_WIN32, NULL,
                      ARCX_ERR_SECURITY_REJECTED, ARCX_PERR_INVALID_UTF8);
        expect_reject(bad_u8[i].bytes, bad_u8[i].len, 0u, ARCX_PATH_POLICY_MACOS_APFS, NULL,
                      ARCX_ERR_SECURITY_REJECTED, ARCX_PERR_INVALID_UTF8);
        expect_reject(bad_u8[i].bytes, bad_u8[i].len, 0u, ARCX_PATH_POLICY_CROSS_STRICT, NULL,
                      ARCX_ERR_SECURITY_REJECTED, ARCX_PERR_INVALID_UTF8);
    }
}

static void test_win32_reserved_and_superscripts(void) {
    /* COM¹ / COM² / COM³ (C2 B9 / B2 / B3) & LPT¹ / LPT² / LPT³ */
    static const char *const com_sup_cases[] = {
        "COM\xC2\xB9",
        "com\xC2\xB2",
        "COM\xC2\xB3.txt",
        "dir/Com\xC2\xB9/leaf.bin",
        "sub/com\xC2\xB2 .tar.gz"
    };
    for (size_t i = 0u; i < sizeof(com_sup_cases) / sizeof(com_sup_cases[0]); i++) {
        size_t len = strlen(com_sup_cases[i]);
        expect_reject((const uint8_t *)com_sup_cases[i], len, 0u,
                      ARCX_PATH_POLICY_NTFS_WIN32, NULL,
                      ARCX_ERR_SECURITY_REJECTED, ARCX_PERR_WIN_RESERVED);
        expect_reject((const uint8_t *)com_sup_cases[i], len, 0u,
                      ARCX_PATH_POLICY_CROSS_STRICT, NULL,
                      ARCX_ERR_SECURITY_REJECTED, ARCX_PERR_WIN_RESERVED);
        expect_ok((const uint8_t *)com_sup_cases[i], len, 0u,
                  ARCX_PATH_POLICY_POSIX_BYTES, ARCX_PATH_ENC_UTF8,
                  (i >= 3u) ? ((i == 3u) ? 3u : 2u) : 1u);
    }

    static const char *const lpt_sup_cases[] = {
        "LPT\xC2\xB9",
        "lpt\xC2\xB2.log",
        "dir/Lpt\xC2\xB3/a.txt",
        "sub/LPT\xC2\xB2 .bin"
    };
    for (size_t i = 0u; i < sizeof(lpt_sup_cases) / sizeof(lpt_sup_cases[0]); i++) {
        size_t len = strlen(lpt_sup_cases[i]);
        expect_reject((const uint8_t *)lpt_sup_cases[i], len, 0u,
                      ARCX_PATH_POLICY_NTFS_WIN32, NULL,
                      ARCX_ERR_SECURITY_REJECTED, ARCX_PERR_WIN_RESERVED);
        expect_reject((const uint8_t *)lpt_sup_cases[i], len, 0u,
                      ARCX_PATH_POLICY_CROSS_STRICT, NULL,
                      ARCX_ERR_SECURITY_REJECTED, ARCX_PERR_WIN_RESERVED);
    }

    /* Directory entry named COM² must also be rejected */
    expect_reject((const uint8_t *)"dir/COM\xC2\xB2/", 10u, 1u,
                  ARCX_PATH_POLICY_CROSS_STRICT, NULL,
                  ARCX_ERR_SECURITY_REJECTED, ARCX_PERR_WIN_RESERVED);

    /* All ASCII base + multi-extension + stem trailing spaces */
    static const char *const ext_cases[] = {
        "CON", "con.txt", "CON .txt", "PRN.tar.gz", "aux .bin", "NUL.md",
        "COM1.log", "com9 .tar.zst", "LPT1.txt", "lpt9 .a.b"
    };
    for (size_t i = 0u; i < sizeof(ext_cases) / sizeof(ext_cases[0]); i++) {
        expect_reject((const uint8_t *)ext_cases[i], strlen(ext_cases[i]), 0u,
                      ARCX_PATH_POLICY_NTFS_WIN32, NULL,
                      ARCX_ERR_SECURITY_REJECTED, ARCX_PERR_WIN_RESERVED);
    }
}

static void test_syntax_precedence_and_security(void) {
    /* Dual-axis verification */
    arcx_path_syntax_policy sp;
    arcx_path_collision_policy cp;
    ASSERT_TRUE(arcx_path_resolve_policies(ARCX_PATH_POLICY_POSIX_BYTES, &sp, &cp) == 0);
    ASSERT_TRUE(sp == ARCX_SYNTAX_POSIX_BYTES && cp == ARCX_COLL_RAW_BYTES);
    ASSERT_TRUE(arcx_path_resolve_policies(ARCX_PATH_POLICY_NTFS_WIN32, &sp, &cp) == 0);
    ASSERT_TRUE(sp == ARCX_SYNTAX_WIN32_STRICT && cp == ARCX_COLL_WIN32_1TO1_LOWER);
    ASSERT_TRUE(arcx_path_resolve_policies(ARCX_PATH_POLICY_MACOS_APFS, &sp, &cp) == 0);
    ASSERT_TRUE(sp == ARCX_SYNTAX_POSIX_UTF8 && cp == ARCX_COLL_UNICODE_NFD_CFOLD);
    ASSERT_TRUE(arcx_path_resolve_policies(ARCX_PATH_POLICY_CROSS_STRICT, &sp, &cp) == 0);
    ASSERT_TRUE(sp == ARCX_SYNTAX_WIN32_STRICT && cp == ARCX_COLL_UNICODE_NFD_CFOLD);

    /* S-01: Empty path */
    expect_reject((const uint8_t *)"", 0u, 0u, ARCX_PATH_POLICY_POSIX_BYTES, NULL,
                  ARCX_ERR_INVALID_ARGUMENT, ARCX_PERR_EMPTY_PATH);

    /* S-02: Embedded NUL */
    expect_reject((const uint8_t *)"dir/a\0b.txt", 11u, 0u, ARCX_PATH_POLICY_POSIX_BYTES, NULL,
                  ARCX_ERR_SECURITY_REJECTED, ARCX_PERR_EMBEDDED_NUL);

    /* S-03: All-separator paths "/" & "///" -> INVALID_ARGUMENT BEFORE leading '/' */
    expect_reject((const uint8_t *)"/", 1u, 1u, ARCX_PATH_POLICY_CROSS_STRICT, NULL,
                  ARCX_ERR_INVALID_ARGUMENT, ARCX_PERR_EMPTY_COMPONENTS);
    expect_reject((const uint8_t *)"///", 3u, 1u, ARCX_PATH_POLICY_POSIX_BYTES, NULL,
                  ARCX_ERR_INVALID_ARGUMENT, ARCX_PERR_EMPTY_COMPONENTS);

    /* S-03b: Non-directory file with trailing '/' -> INVALID_ARGUMENT */
    expect_reject((const uint8_t *)"file.txt/", 9u, 0u, ARCX_PATH_POLICY_POSIX_BYTES, NULL,
                  ARCX_ERR_INVALID_ARGUMENT, ARCX_PERR_FILE_TRAILING_SLASH);

    /* S-05: Leading '/' with component -> SECURITY_REJECTED */
    expect_reject((const uint8_t *)"/etc/passwd", 11u, 0u, ARCX_PATH_POLICY_POSIX_BYTES, NULL,
                  ARCX_ERR_SECURITY_REJECTED, ARCX_PERR_ABSOLUTE_PATH);
    expect_reject((const uint8_t *)"//root", 6u, 0u, ARCX_PATH_POLICY_CROSS_STRICT, NULL,
                  ARCX_ERR_SECURITY_REJECTED, ARCX_PERR_ABSOLUTE_PATH);

    /* S-06 & 10_backslash_sep: Backslash, UNC, device prefixes, drive prefixes across ALL 4 policies */
    static const char *const bs_cases[] = {
        "sub\\evil.txt", "\\\\server\\share", "\\\\?\\C:\\x", "\\\\.\\NUL"
    };
    for (size_t i = 0u; i < sizeof(bs_cases) / sizeof(bs_cases[0]); i++) {
        for (int p = 1; p <= 4; p++) {
            expect_reject((const uint8_t *)bs_cases[i], strlen(bs_cases[i]), 0u,
                          (arcx_path_policy)p, NULL,
                          ARCX_ERR_SECURITY_REJECTED, ARCX_PERR_BACKSLASH_SEP);
        }
    }
    expect_reject((const uint8_t *)"C:rel.txt", 9u, 0u, ARCX_PATH_POLICY_POSIX_BYTES, NULL,
                  ARCX_ERR_SECURITY_REJECTED, ARCX_PERR_WIN_DRIVE_PREFIX);

    /* Dot traversal */
    expect_reject((const uint8_t *)"a/../b", 6u, 0u, ARCX_PATH_POLICY_POSIX_BYTES, NULL,
                  ARCX_ERR_SECURITY_REJECTED, ARCX_PERR_TRAVERSAL_DOT);
    expect_reject((const uint8_t *)"./b", 3u, 0u, ARCX_PATH_POLICY_POSIX_BYTES, NULL,
                  ARCX_ERR_SECURITY_REJECTED, ARCX_PERR_TRAVERSAL_DOT);

    /* 13, 14, 15, 19: Win32 illegal chars & trailing dot/space */
    expect_reject((const uint8_t *)"sub/a:b.txt", 11u, 0u, ARCX_PATH_POLICY_NTFS_WIN32, NULL,
                  ARCX_ERR_SECURITY_REJECTED, ARCX_PERR_WIN_ILLEGAL_CHAR);
    expect_reject((const uint8_t *)"sub/name ", 9u, 0u, ARCX_PATH_POLICY_NTFS_WIN32, NULL,
                  ARCX_ERR_SECURITY_REJECTED, ARCX_PERR_TRAILING_SPACE_DOT);
    expect_reject((const uint8_t *)"sub/name.", 9u, 0u, ARCX_PATH_POLICY_NTFS_WIN32, NULL,
                  ARCX_ERR_SECURITY_REJECTED, ARCX_PERR_TRAILING_SPACE_DOT);
    expect_reject((const uint8_t *)"sub/evil . ", 11u, 0u, ARCX_PATH_POLICY_CROSS_STRICT, NULL,
                  ARCX_ERR_SECURITY_REJECTED, ARCX_PERR_TRAILING_SPACE_DOT);

    /* 17_valid_emoji_zh */
    const uint8_t emoji[] = "dir/\xE4\xB8\xAD\xE6\x96\x87_\xF0\x9F\x9A\x80.txt";
    for (int p = 1; p <= 4; p++) {
        expect_ok(emoji, sizeof(emoji) - 1u, 0u, (arcx_path_policy)p, ARCX_PATH_ENC_UTF8, 2u);
    }

    /* S-08: Oversized path (> 4096B) */
    uint8_t long_path[4098];
    memset(long_path, 'a', sizeof(long_path));
    long_path[sizeof(long_path) - 1u] = '\0';
    expect_reject(long_path, 4097u, 0u, ARCX_PATH_POLICY_CROSS_STRICT, NULL,
                  ARCX_ERR_RESOURCE_LIMIT, ARCX_PERR_PATH_TOO_LONG);
}

int main(void) {
    test_snapshot_isolation_and_lifecycle();
    test_rfc3629_utf8_boundaries();
    test_win32_reserved_and_superscripts();
    test_syntax_precedence_and_security();
    printf("[Unit P1-02B] test_path_parser PASS\n");
    return 0;
}
