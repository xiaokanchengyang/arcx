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

typedef enum matrix_expect_kind {
    EXPECT_OK = 0,
    EXPECT_REJECT = 1
} matrix_expect_kind;

typedef struct policy_expectation {
    matrix_expect_kind kind;
    arcx_error_category cat;
    int32_t subcode;
} policy_expectation;

typedef struct p0_10_matrix_case {
    const char *id;
    const uint8_t *e1;
    size_t e1_len;
    uint8_t e1_dir;
    const uint8_t *e2; /* NULL for single-entry parser cases */
    size_t e2_len;
    uint8_t e2_dir;
    policy_expectation expect[4]; /* POSIX_BYTES, NTFS_WIN32, MACOS_APFS, CROSS_STRICT */
} p0_10_matrix_case;

#define EXP_OK { EXPECT_OK, ARCX_ERR_NONE, 0 }
#define EXP_REJ(c, s) { EXPECT_REJECT, (c), (s) }

static void verify_single_case(const p0_10_matrix_case *tc, int pol_idx) {
    static const arcx_path_policy policies[4] = {
        ARCX_PATH_POLICY_POSIX_BYTES,
        ARCX_PATH_POLICY_NTFS_WIN32,
        ARCX_PATH_POLICY_MACOS_APFS,
        ARCX_PATH_POLICY_CROSS_STRICT
    };
    const policy_expectation exp = tc->expect[pol_idx];

    arcx_collision_options opts;
    arcx_collision_options_init(&opts, policies[pol_idx], NULL);
    arcx_collision_index *idx = NULL;
    arcx_error *err = NULL;
    ASSERT_TRUE(arcx_collision_index_create(&opts, &idx, &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(err == NULL && idx != NULL);

    arcx_path_input in1;
    arcx_path_input_init(&in1, tc->e1, tc->e1_len, tc->e1_dir);
    arcx_prepared_path *pp1 = NULL;
    arcx_result_status st1 = arcx_collision_index_insert_input(idx, &in1, &pp1, &err);

    if (tc->e2 == NULL) {
        if (exp.kind == EXPECT_OK) {
            ASSERT_TRUE(st1 == ARCX_STATUS_OK && err == NULL && pp1 != NULL);
            arcx_path_view v1 = arcx_prepared_path_as_view(pp1);
            ASSERT_TRUE(v1.raw_len == tc->e1_len);
            ASSERT_TRUE(memcmp(v1.raw_bytes, tc->e1, tc->e1_len) == 0);
        } else {
            ASSERT_TRUE(st1 == ARCX_STATUS_ERROR && pp1 == NULL && err != NULL);
            ASSERT_TRUE(arcx_error_get_category(err) == exp.cat);
            ASSERT_TRUE(arcx_error_get_code(err) == exp.subcode);
            arcx_error_free(err);
            err = NULL;
        }
        arcx_prepared_path_destroy(pp1);
        arcx_collision_index_destroy(idx);
        return;
    }

    /* Two-entry case: first entry depends on UTF-8 validity */
    if (st1 != ARCX_STATUS_OK) {
        /* Case 16_raw_non_utf8_posix rejects entry 1 directly on non-POSIX policies */
        ASSERT_TRUE(exp.kind == EXPECT_REJECT);
        ASSERT_TRUE(err != NULL);
        ASSERT_TRUE(arcx_error_get_category(err) == exp.cat);
        ASSERT_TRUE(arcx_error_get_code(err) == exp.subcode);
        arcx_error_free(err);
        arcx_collision_index_destroy(idx);
        return;
    }

    arcx_path_view v1 = arcx_prepared_path_as_view(pp1);
    ASSERT_TRUE(v1.raw_len == tc->e1_len && memcmp(v1.raw_bytes, tc->e1, tc->e1_len) == 0);

    arcx_path_input in2;
    arcx_path_input_init(&in2, tc->e2, tc->e2_len, tc->e2_dir);
    arcx_prepared_path *pp2 = NULL;
    arcx_result_status st2 = arcx_collision_index_insert_input(idx, &in2, &pp2, &err);

    if (exp.kind == EXPECT_OK) {
        ASSERT_TRUE(st2 == ARCX_STATUS_OK && err == NULL && pp2 != NULL);
        arcx_path_view v2 = arcx_prepared_path_as_view(pp2);
        ASSERT_TRUE(v2.raw_len == tc->e2_len && memcmp(v2.raw_bytes, tc->e2, tc->e2_len) == 0);
    } else {
        ASSERT_TRUE(st2 == ARCX_STATUS_ERROR && pp2 == NULL && err != NULL);
        if (arcx_error_get_category(err) != exp.cat || arcx_error_get_code(err) != exp.subcode) {
            fprintf(stderr, "Mismatch on %s pol=%d: got cat=%d code=%d vs exp cat=%d code=%d\n",
                    tc->id, pol_idx, (int)arcx_error_get_category(err), arcx_error_get_code(err),
                    (int)exp.cat, exp.subcode);
            exit(1);
        }
        arcx_error_free(err);
    }

    arcx_prepared_path_destroy(pp1);
    arcx_prepared_path_destroy(pp2);
    arcx_collision_index_destroy(idx);
}

int main(void) {
    /* Exact 20 cases from P0-10 x 4 policies = 80 executable checks */
    static const uint8_t raw_non_utf8[] = { 'b', 'i', 'n', '/', 0xFFu, 0xFEu, '.', 'd', 'a', 't' };

    const p0_10_matrix_case matrix[20] = {
        /* 01 */ { "01_nfc_vs_nfd_cafe",
            (const uint8_t *)"dir/caf\xC3\xA9.txt", 13u, 0u,
            (const uint8_t *)"dir/cafe\xCC\x81.txt", 14u, 0u,
            { EXP_OK, EXP_OK,
              EXP_REJ(ARCX_ERR_CONFLICT, ARCX_PERR_COLLISION_UNICODE_NORM),
              EXP_REJ(ARCX_ERR_CONFLICT, ARCX_PERR_COLLISION_UNICODE_NORM) } },
        /* 02 */ { "02_ascii_case",
            (const uint8_t *)"Readme.md", 9u, 0u,
            (const uint8_t *)"README.MD", 9u, 0u,
            { EXP_OK,
              EXP_REJ(ARCX_ERR_CONFLICT, ARCX_PERR_COLLISION_CASE),
              EXP_REJ(ARCX_ERR_CONFLICT, ARCX_PERR_COLLISION_CASE),
              EXP_REJ(ARCX_ERR_CONFLICT, ARCX_PERR_COLLISION_CASE) } },
        /* 03 */ { "03_unicode_case_eacute",
            (const uint8_t *)"caf\xC3\x89.txt", 9u, 0u,
            (const uint8_t *)"caf\xC3\xA9.txt", 9u, 0u,
            { EXP_OK,
              EXP_REJ(ARCX_ERR_CONFLICT, ARCX_PERR_COLLISION_CASE),
              EXP_REJ(ARCX_ERR_CONFLICT, ARCX_PERR_COLLISION_CASE),
              EXP_REJ(ARCX_ERR_CONFLICT, ARCX_PERR_COLLISION_CASE) } },
        /* 04 */ { "04_unicode_case_greek",
            (const uint8_t *)"\xCE\xA9.txt", 6u, 0u,
            (const uint8_t *)"\xCF\x89.txt", 6u, 0u,
            { EXP_OK,
              EXP_REJ(ARCX_ERR_CONFLICT, ARCX_PERR_COLLISION_CASE),
              EXP_REJ(ARCX_ERR_CONFLICT, ARCX_PERR_COLLISION_CASE),
              EXP_REJ(ARCX_ERR_CONFLICT, ARCX_PERR_COLLISION_CASE) } },
        /* 05 */ { "05_german_sharp_s",
            (const uint8_t *)"stra\xC3\x9F" "e.txt", 11u, 0u,
            (const uint8_t *)"STRASSE.txt", 11u, 0u,
            { EXP_OK, EXP_OK,
              EXP_REJ(ARCX_ERR_CONFLICT, ARCX_PERR_COLLISION_CASE),
              EXP_REJ(ARCX_ERR_CONFLICT, ARCX_PERR_COLLISION_CASE) } },
        /* 06 */ { "06_nfc_plus_case",
            (const uint8_t *)"CAF\xC3\x89.txt", 9u, 0u,
            (const uint8_t *)"cafe\xCC\x81.txt", 10u, 0u,
            { EXP_OK, EXP_OK,
              EXP_REJ(ARCX_ERR_CONFLICT, ARCX_PERR_COLLISION_CASE),
              EXP_REJ(ARCX_ERR_CONFLICT, ARCX_PERR_COLLISION_CASE) } },
        /* 07 */ { "07_duplicate_exact",
            (const uint8_t *)"sub/file.bin", 12u, 0u,
            (const uint8_t *)"sub/file.bin", 12u, 0u,
            { EXP_REJ(ARCX_ERR_CONFLICT, ARCX_PERR_COLLISION_EXACT),
              EXP_REJ(ARCX_ERR_CONFLICT, ARCX_PERR_COLLISION_EXACT),
              EXP_REJ(ARCX_ERR_CONFLICT, ARCX_PERR_COLLISION_EXACT),
              EXP_REJ(ARCX_ERR_CONFLICT, ARCX_PERR_COLLISION_EXACT) } },
        /* 08 */ { "08_file_then_subfile",
            (const uint8_t *)"pkg/item", 8u, 0u,
            (const uint8_t *)"pkg/item/sub.txt", 16u, 0u,
            { EXP_REJ(ARCX_ERR_CONFLICT, ARCX_PERR_COLLISION_FILE_DIR),
              EXP_REJ(ARCX_ERR_CONFLICT, ARCX_PERR_COLLISION_FILE_DIR),
              EXP_REJ(ARCX_ERR_CONFLICT, ARCX_PERR_COLLISION_FILE_DIR),
              EXP_REJ(ARCX_ERR_CONFLICT, ARCX_PERR_COLLISION_FILE_DIR) } },
        /* 09 */ { "09_dir_then_samefile",
            (const uint8_t *)"pkg/obj", 7u, 1u,
            (const uint8_t *)"pkg/OBJ", 7u, 0u,
            { EXP_OK,
              EXP_REJ(ARCX_ERR_CONFLICT, ARCX_PERR_COLLISION_FILE_DIR),
              EXP_REJ(ARCX_ERR_CONFLICT, ARCX_PERR_COLLISION_FILE_DIR),
              EXP_REJ(ARCX_ERR_CONFLICT, ARCX_PERR_COLLISION_FILE_DIR) } },
        /* 10 */ { "10_backslash_sep",
            (const uint8_t *)"sub\\evil.txt", 12u, 0u,
            NULL, 0u, 0u,
            { EXP_REJ(ARCX_ERR_SECURITY_REJECTED, ARCX_PERR_BACKSLASH_SEP),
              EXP_REJ(ARCX_ERR_SECURITY_REJECTED, ARCX_PERR_BACKSLASH_SEP),
              EXP_REJ(ARCX_ERR_SECURITY_REJECTED, ARCX_PERR_BACKSLASH_SEP),
              EXP_REJ(ARCX_ERR_SECURITY_REJECTED, ARCX_PERR_BACKSLASH_SEP) } },
        /* 11 */ { "11_win_reserved_con",
            (const uint8_t *)"CON", 3u, 0u,
            NULL, 0u, 0u,
            { EXP_OK,
              EXP_REJ(ARCX_ERR_SECURITY_REJECTED, ARCX_PERR_WIN_RESERVED),
              EXP_OK,
              EXP_REJ(ARCX_ERR_SECURITY_REJECTED, ARCX_PERR_WIN_RESERVED) } },
        /* 12 */ { "12_win_reserved_nul_ext",
            (const uint8_t *)"sub/nul.tar.gz", 14u, 0u,
            NULL, 0u, 0u,
            { EXP_OK,
              EXP_REJ(ARCX_ERR_SECURITY_REJECTED, ARCX_PERR_WIN_RESERVED),
              EXP_OK,
              EXP_REJ(ARCX_ERR_SECURITY_REJECTED, ARCX_PERR_WIN_RESERVED) } },
        /* 13 */ { "13_win_illegal_colon",
            (const uint8_t *)"sub/a:b.txt", 11u, 0u,
            NULL, 0u, 0u,
            { EXP_OK,
              EXP_REJ(ARCX_ERR_SECURITY_REJECTED, ARCX_PERR_WIN_ILLEGAL_CHAR),
              EXP_OK,
              EXP_REJ(ARCX_ERR_SECURITY_REJECTED, ARCX_PERR_WIN_ILLEGAL_CHAR) } },
        /* 14 */ { "14_trailing_space",
            (const uint8_t *)"sub/name ", 9u, 0u,
            NULL, 0u, 0u,
            { EXP_OK,
              EXP_REJ(ARCX_ERR_SECURITY_REJECTED, ARCX_PERR_TRAILING_SPACE_DOT),
              EXP_OK,
              EXP_REJ(ARCX_ERR_SECURITY_REJECTED, ARCX_PERR_TRAILING_SPACE_DOT) } },
        /* 15 */ { "15_trailing_dot",
            (const uint8_t *)"sub/name.", 9u, 0u,
            NULL, 0u, 0u,
            { EXP_OK,
              EXP_REJ(ARCX_ERR_SECURITY_REJECTED, ARCX_PERR_TRAILING_SPACE_DOT),
              EXP_OK,
              EXP_REJ(ARCX_ERR_SECURITY_REJECTED, ARCX_PERR_TRAILING_SPACE_DOT) } },
        /* 16 */ { "16_raw_non_utf8_posix",
            raw_non_utf8, sizeof(raw_non_utf8), 0u,
            raw_non_utf8, sizeof(raw_non_utf8), 0u,
            { EXP_REJ(ARCX_ERR_CONFLICT, ARCX_PERR_COLLISION_EXACT),
              EXP_REJ(ARCX_ERR_SECURITY_REJECTED, ARCX_PERR_INVALID_UTF8),
              EXP_REJ(ARCX_ERR_SECURITY_REJECTED, ARCX_PERR_INVALID_UTF8),
              EXP_REJ(ARCX_ERR_SECURITY_REJECTED, ARCX_PERR_INVALID_UTF8) } },
        /* 17 */ { "17_valid_emoji_zh",
            (const uint8_t *)"dir/\xE4\xB8\xAD\xE6\x96\x87_\xF0\x9F\x9A\x80.txt", 19u, 0u,
            NULL, 0u, 0u,
            { EXP_OK, EXP_OK, EXP_OK, EXP_OK } },
        /* 18 */ { "18_dup_slash_collapse",
            (const uint8_t *)"sub//file.bin", 13u, 0u,
            (const uint8_t *)"sub/file.bin", 12u, 0u,
            { EXP_REJ(ARCX_ERR_CONFLICT, ARCX_PERR_COLLISION_EXACT),
              EXP_REJ(ARCX_ERR_CONFLICT, ARCX_PERR_COLLISION_EXACT),
              EXP_REJ(ARCX_ERR_CONFLICT, ARCX_PERR_COLLISION_EXACT),
              EXP_REJ(ARCX_ERR_CONFLICT, ARCX_PERR_COLLISION_EXACT) } },
        /* 19 */ { "19_trailing_space_dot_mix",
            (const uint8_t *)"sub/evil . ", 11u, 0u,
            NULL, 0u, 0u,
            { EXP_OK,
              EXP_REJ(ARCX_ERR_SECURITY_REJECTED, ARCX_PERR_TRAILING_SPACE_DOT),
              EXP_OK,
              EXP_REJ(ARCX_ERR_SECURITY_REJECTED, ARCX_PERR_TRAILING_SPACE_DOT) } },
        /* 20 */ { "20_case_file_vs_subdir",
            (const uint8_t *)"pkg/sub", 7u, 0u,
            (const uint8_t *)"PKG/SUB/leaf.txt", 16u, 0u,
            { EXP_OK,
              EXP_REJ(ARCX_ERR_CONFLICT, ARCX_PERR_COLLISION_FILE_DIR),
              EXP_REJ(ARCX_ERR_CONFLICT, ARCX_PERR_COLLISION_FILE_DIR),
              EXP_REJ(ARCX_ERR_CONFLICT, ARCX_PERR_COLLISION_FILE_DIR) } }
    };

    size_t executed = 0u;
    for (size_t i = 0u; i < 20u; i++) {
        for (int pol = 0; pol < 4; pol++) {
            verify_single_case(&matrix[i], pol);
            executed++;
        }
    }
    ASSERT_TRUE(executed == 80u);
    printf("[Unit P1-02B] test_path_matrix_20x4 PASS (80/80 checks)\n");
    return 0;
}
