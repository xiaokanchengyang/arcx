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

typedef struct fault_oom_ctx {
    size_t fail_at;
    size_t count;
} fault_oom_ctx;

static void *fault_alloc(size_t size, void *ud) {
    fault_oom_ctx *c = (fault_oom_ctx *)ud;
    if (c->count == c->fail_at) {
        c->count++;
        return NULL;
    }
    c->count++;
    return malloc(size);
}

static void fault_free(void *ptr, void *ud) {
    (void)ud;
    free(ptr);
}

static void test_oom_all_parser_points(void) {
    const uint8_t raw[] = "dir/caf\xC3\xA9/file.txt";
    arcx_path_input in;
    arcx_path_input_init(&in, raw, sizeof(raw) - 1u, 0u);

    const arcx_path_policy pols[3] = {
        ARCX_PATH_POLICY_POSIX_BYTES,
        ARCX_PATH_POLICY_NTFS_WIN32,
        ARCX_PATH_POLICY_CROSS_STRICT
    };
    for (size_t pi = 0u; pi < 3u; pi++) {
        for (size_t fail_pt = 0u; fail_pt < 24u; fail_pt++) {
            fault_oom_ctx oc = { fail_pt, 0u };
            arcx_path_alloc_hooks hooks = { fault_alloc, fault_free, &oc };
            arcx_prepared_path *pp = (arcx_prepared_path *)(void *)0x1;
            arcx_error *err = NULL;

            arcx_path_set_alloc_hooks_for_test(&hooks);
            arcx_result_status st = arcx_prepared_path_create(&in, pols[pi], NULL, &pp, &err);
            arcx_path_set_alloc_hooks_for_test(NULL);

            if (st == ARCX_STATUS_OK) {
                ASSERT_TRUE(err == NULL && pp != NULL);
                arcx_prepared_path_destroy(pp);
                break;
            }
            ASSERT_TRUE(pp == NULL && err != NULL);
            ASSERT_TRUE(arcx_error_get_category(err) == ARCX_ERR_INTERNAL);
            ASSERT_TRUE(arcx_error_get_code(err) == ARCX_PERR_OOM);
            arcx_error_free(err);
        }
    }

    /* out_err == NULL OOM & invalid limits structure rejection */
    {
        fault_oom_ctx oc_null = { 0u, 0u };
        arcx_path_alloc_hooks hooks_null = { fault_alloc, fault_free, &oc_null };
        arcx_prepared_path *pp_null = (arcx_prepared_path *)(void *)0x1;
        arcx_path_set_alloc_hooks_for_test(&hooks_null);
        ASSERT_TRUE(arcx_prepared_path_create(&in, ARCX_PATH_POLICY_CROSS_STRICT, NULL, &pp_null, NULL) == ARCX_STATUS_ERROR);
        arcx_path_set_alloc_hooks_for_test(NULL);
        ASSERT_TRUE(pp_null == NULL);

        arcx_resource_limits bad_lim;
        memset(&bad_lim, 0, sizeof(bad_lim));
        arcx_error *lerr = NULL;
        ASSERT_TRUE(arcx_prepared_path_create(&in, ARCX_PATH_POLICY_CROSS_STRICT, &bad_lim, &pp_null, &lerr) == ARCX_STATUS_ERROR);
        ASSERT_TRUE(pp_null == NULL && lerr != NULL);
        ASSERT_TRUE(arcx_error_get_category(lerr) == ARCX_ERR_INVALID_ARGUMENT);
        ASSERT_TRUE(arcx_error_get_code(lerr) == ARCX_PERR_INVALID_ARG);
        arcx_error_free(lerr);
    }

    /* Index create OOM at every point */
    arcx_collision_options opts;
    arcx_collision_options_init(&opts, ARCX_PATH_POLICY_CROSS_STRICT, NULL);
    for (size_t fail_pt = 0u; fail_pt < 8u; fail_pt++) {
        fault_oom_ctx oc = { fail_pt, 0u };
        arcx_path_alloc_hooks hooks = { fault_alloc, fault_free, &oc };
        arcx_collision_index *idx = (arcx_collision_index *)(void *)0x1;
        arcx_error *err = NULL;

        arcx_path_set_alloc_hooks_for_test(&hooks);
        arcx_result_status st = arcx_collision_index_create(&opts, &idx, &err);
        arcx_path_set_alloc_hooks_for_test(NULL);

        if (st == ARCX_STATUS_OK) {
            ASSERT_TRUE(err == NULL && idx != NULL);
            arcx_collision_index_destroy(idx);
            break;
        }
        ASSERT_TRUE(idx == NULL && err != NULL);
        ASSERT_TRUE(arcx_error_get_category(err) == ARCX_ERR_INTERNAL);
        ASSERT_TRUE(arcx_error_get_code(err) == ARCX_PERR_OOM);
        arcx_error_free(err);
    }
}

static void test_deep_tree_and_limits(void) {
    /* S-07: Default depth=128 rejects 129 components; 1000-level deep tree frees iteratively */
    char deep129[512];
    size_t pos = 0u;
    for (int i = 0; i < 129; i++) {
        deep129[pos++] = 'a';
        deep129[pos++] = (i < 128) ? '/' : 'f';
    }
    deep129[pos] = '\0';

    arcx_path_input in129;
    arcx_path_input_init(&in129, (const uint8_t *)deep129, pos, 0u);
    arcx_prepared_path *pp = NULL;
    arcx_error *err = NULL;
    ASSERT_TRUE(arcx_prepared_path_create(&in129, ARCX_PATH_POLICY_CROSS_STRICT, NULL, &pp, &err) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(arcx_error_get_category(err) == ARCX_ERR_RESOURCE_LIMIT);
    ASSERT_TRUE(arcx_error_get_code(err) == ARCX_PERR_DEPTH_EXCEEDED);
    arcx_error_free(err);

    /* Build 1000-component tree with relaxed limits and destroy iteratively */
    size_t cap1000 = 2500u;
    char *deep1000 = (char *)malloc(cap1000);
    ASSERT_TRUE(deep1000 != NULL);
    pos = 0u;
    for (int i = 0; i < 1000; i++) {
        deep1000[pos++] = 'd';
        if (i < 999) {
            deep1000[pos++] = '/';
        }
    }
    deep1000[pos] = '\0';

    arcx_resource_limits lim;
    ASSERT_TRUE(arcx_resource_limits_init(&lim, (uint32_t)sizeof(lim), NULL) == ARCX_STATUS_OK);
    lim.max_path_length = 4096u;
    lim.max_directory_depth = 1024u;
    lim.max_entries = 10u;

    arcx_collision_options opts;
    arcx_collision_options_init(&opts, ARCX_PATH_POLICY_CROSS_STRICT, &lim);
    arcx_collision_index *idx = NULL;
    ASSERT_TRUE(arcx_collision_index_create(&opts, &idx, &err) == ARCX_STATUS_OK);

    arcx_path_input in1000;
    arcx_path_input_init(&in1000, (const uint8_t *)deep1000, pos, 0u);
    ASSERT_TRUE(arcx_collision_index_insert_input(idx, &in1000, &pp, &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(pp != NULL && pp->comp_count == 1000u);
    arcx_collision_stats st = arcx_collision_index_get_stats(idx);
    ASSERT_TRUE(st.archive_entry_count == 1u);
    ASSERT_TRUE(st.trie_node_count == 1000u);

    arcx_prepared_path_destroy(pp);
    arcx_collision_index_destroy(idx);
    free(deep1000);

    /* Per-directory children budget (1304) and max_entries budget (1303) */
    lim.max_directory_depth = 128u;
    lim.max_entries = 100u;
    arcx_collision_options_init(&opts, ARCX_PATH_POLICY_POSIX_BYTES, &lim);
    opts.max_children_per_dir = 4u;
    ASSERT_TRUE(arcx_collision_index_create(&opts, &idx, &err) == ARCX_STATUS_OK);
    for (int i = 0; i < 4; i++) {
        char buf[16];
        snprintf(buf, sizeof(buf), "k_%d.txt", i);
        arcx_path_input ki;
        arcx_path_input_init(&ki, (const uint8_t *)buf, strlen(buf), 0u);
        ASSERT_TRUE(arcx_collision_index_insert_input(idx, &ki, NULL, &err) == ARCX_STATUS_OK);
    }
    arcx_path_input overflow_child;
    arcx_path_input_init(&overflow_child, (const uint8_t *)"k_4.txt", 7u, 0u);
    ASSERT_TRUE(arcx_collision_index_insert_input(idx, &overflow_child, NULL, &err) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(arcx_error_get_category(err) == ARCX_ERR_RESOURCE_LIMIT);
    ASSERT_TRUE(arcx_error_get_code(err) == ARCX_PERR_DIR_CHILDREN_LIMIT);
    arcx_error_free(err);
    arcx_collision_index_destroy(idx);

    /* max_entries exact limit (1303) */
    lim.max_entries = 2u;
    arcx_collision_options_init(&opts, ARCX_PATH_POLICY_POSIX_BYTES, &lim);
    ASSERT_TRUE(arcx_collision_index_create(&opts, &idx, &err) == ARCX_STATUS_OK);
    arcx_path_input e1, e2, e3;
    arcx_path_input_init(&e1, (const uint8_t *)"a/f1", 4u, 0u);
    arcx_path_input_init(&e2, (const uint8_t *)"a/f2", 4u, 0u);
    arcx_path_input_init(&e3, (const uint8_t *)"a/f3", 4u, 0u);
    ASSERT_TRUE(arcx_collision_index_insert_input(idx, &e1, NULL, &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_collision_index_insert_input(idx, &e2, NULL, &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_collision_index_insert_input(idx, &e3, NULL, &err) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(arcx_error_get_category(err) == ARCX_ERR_RESOURCE_LIMIT);
    ASSERT_TRUE(arcx_error_get_code(err) == ARCX_PERR_ENTRIES_EXCEEDED);
    arcx_error_free(err);
    arcx_collision_index_destroy(idx);
}

static void test_bidirectional_dir_file_and_unicode_edges(void) {
    /* S-04: multi-slash collapse + directory merge + S-11 reverse file/dir order + DIR->FILE */
    arcx_collision_options opts;
    arcx_collision_options_init(&opts, ARCX_PATH_POLICY_CROSS_STRICT, NULL);
    arcx_collision_index *idx = NULL;
    arcx_error *err = NULL;
    ASSERT_TRUE(arcx_collision_index_create(&opts, &idx, &err) == ARCX_STATUS_OK);

    const char *p1 = "a///b//c.txt";
    const char *p2 = "a/b/c.txt";
    const char *d1 = "dir///";
    const char *d2 = "DIR";
    const char *d2file = "dir";

    arcx_path_input in;
    arcx_path_input_init(&in, (const uint8_t *)p1, strlen(p1), 0u);
    ASSERT_TRUE(arcx_collision_index_insert_input(idx, &in, NULL, &err) == ARCX_STATUS_OK);
    arcx_path_input_init(&in, (const uint8_t *)p2, strlen(p2), 0u);
    ASSERT_TRUE(arcx_collision_index_insert_input(idx, &in, NULL, &err) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(arcx_error_get_code(err) == ARCX_PERR_COLLISION_EXACT);
    arcx_error_free(err);

    /* Subpath before parent file (reverse order of 08) */
    arcx_path_input_init(&in, (const uint8_t *)"a/b", 3u, 0u);
    ASSERT_TRUE(arcx_collision_index_insert_input(idx, &in, NULL, &err) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(arcx_error_get_code(err) == ARCX_PERR_COLLISION_FILE_DIR);
    arcx_error_free(err);

    /* Explicit dir/// + different-case DIR merge, then FILE conflict */
    arcx_path_input_init(&in, (const uint8_t *)d1, strlen(d1), 1u);
    ASSERT_TRUE(arcx_collision_index_insert_input(idx, &in, NULL, &err) == ARCX_STATUS_OK);
    arcx_path_input_init(&in, (const uint8_t *)d2, strlen(d2), 1u);
    ASSERT_TRUE(arcx_collision_index_insert_input(idx, &in, NULL, &err) == ARCX_STATUS_OK);
    arcx_path_input_init(&in, (const uint8_t *)d2file, strlen(d2file), 0u);
    ASSERT_TRUE(arcx_collision_index_insert_input(idx, &in, NULL, &err) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(arcx_error_get_code(err) == ARCX_PERR_COLLISION_FILE_DIR);
    arcx_error_free(err);

    /* S-10 Unicode case edges: Turkish İ (U+0130) vs i\u0307, Greek Σ/σ/ς */
    const uint8_t turk_upper[] = "\xC4\xB0.txt";          /* UTF-8 U+0130 */
    const uint8_t turk_decomp[] = "i\xCC\x87.txt";        /* 'i' + U+0307 */
    arcx_path_input_init(&in, turk_upper, sizeof(turk_upper) - 1u, 0u);
    ASSERT_TRUE(arcx_collision_index_insert_input(idx, &in, NULL, &err) == ARCX_STATUS_OK);
    arcx_path_input_init(&in, turk_decomp, sizeof(turk_decomp) - 1u, 0u);
    ASSERT_TRUE(arcx_collision_index_insert_input(idx, &in, NULL, &err) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(arcx_error_get_category(err) == ARCX_ERR_CONFLICT);
    arcx_error_free(err);

    const uint8_t sigma_upper[] = "\xCE\xA3.txt";         /* Σ */
    const uint8_t sigma_final[] = "\xCF\x82.txt";         /* ς */
    arcx_path_input_init(&in, sigma_upper, sizeof(sigma_upper) - 1u, 0u);
    ASSERT_TRUE(arcx_collision_index_insert_input(idx, &in, NULL, &err) == ARCX_STATUS_OK);
    arcx_path_input_init(&in, sigma_final, sizeof(sigma_final) - 1u, 0u);
    ASSERT_TRUE(arcx_collision_index_insert_input(idx, &in, NULL, &err) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(arcx_error_get_code(err) == ARCX_PERR_COLLISION_CASE);
    arcx_error_free(err);

    arcx_collision_index_destroy(idx);
}

static void test_subcode_mapping_completeness(void) {
    static const int32_t codes[] = {
        ARCX_PERR_EMPTY_PATH, ARCX_PERR_EMPTY_COMPONENTS, ARCX_PERR_INVALID_ARG,
        ARCX_PERR_FILE_TRAILING_SLASH, ARCX_PERR_EMBEDDED_NUL, ARCX_PERR_BACKSLASH_SEP,
        ARCX_PERR_WIN_DRIVE_PREFIX, ARCX_PERR_ABSOLUTE_PATH, ARCX_PERR_TRAVERSAL_DOT,
        ARCX_PERR_INVALID_UTF8, ARCX_PERR_WIN_ILLEGAL_CHAR, ARCX_PERR_WIN_RESERVED,
        ARCX_PERR_TRAILING_SPACE_DOT, ARCX_PERR_PATH_TOO_LONG, ARCX_PERR_DEPTH_EXCEEDED,
        ARCX_PERR_ENTRIES_EXCEEDED, ARCX_PERR_DIR_CHILDREN_LIMIT, ARCX_PERR_HASH_PROBE_BUDGET,
        ARCX_PERR_TRIE_NODES_EXCEEDED, ARCX_PERR_COLLISION_EXACT, ARCX_PERR_COLLISION_CASE,
        ARCX_PERR_COLLISION_UNICODE_NORM, ARCX_PERR_COLLISION_FILE_DIR,
        ARCX_PERR_OOM, ARCX_PERR_RNG_FAILED
    };
    for (size_t i = 0u; i < sizeof(codes) / sizeof(codes[0]); i++) {
        ASSERT_TRUE(arcx_path_error_category_for_subcode(codes[i]) != ARCX_ERR_NONE);
    }
    ASSERT_TRUE(arcx_path_error_category_for_subcode(99999) == ARCX_ERR_NONE);
}

static void run_fuzz_input(const uint8_t *buf, size_t len) {
    for (int pol = 1; pol <= 4; pol++) {
        arcx_path_input in;
        arcx_path_input_init(&in, buf, len, (len > 0u && (buf[len - 1u] == (uint8_t)'/')) ? 1u : 0u);

        arcx_prepared_path *pp = NULL;
        arcx_error *err = NULL;
        arcx_result_status st = arcx_prepared_path_create(&in, (arcx_path_policy)pol, NULL, &pp, &err);
        if (st == ARCX_STATUS_OK) {
            ASSERT_TRUE(err == NULL && pp != NULL);
            arcx_path_view v = arcx_prepared_path_as_view(pp);
            ASSERT_TRUE(v.raw_len == len && memcmp(v.raw_bytes, buf, len) == 0);
            ASSERT_TRUE(v.display_utf8 != NULL);
            ASSERT_TRUE(arcx_path_validate_utf8_rfc3629(
                (const uint8_t *)v.display_utf8, strlen(v.display_utf8)) == 1);
            arcx_prepared_path_destroy(pp);
        } else {
            ASSERT_TRUE(pp == NULL && err != NULL);
            ASSERT_TRUE(arcx_error_get_category(err) != ARCX_ERR_NONE);
            ASSERT_TRUE(arcx_error_get_code(err) >= 1101);
            arcx_error_free(err);
        }
    }
}

static void test_property_and_deterministic_fuzz(void) {
    /* Verify monotonic syntax strictness: CROSS_STRICT acceptance implies POSIX_BYTES, NTFS_WIN32, MACOS_APFS accept */
    uint32_t rng = UINT32_C(0xA5C391E7);
    uint8_t buf[96];

    for (unsigned int iter = 0u; iter < 2500u; iter++) {
        size_t len = (size_t)(iter % 80u);
        for (size_t i = 0u; i < len; i++) {
            rng ^= rng << 13u;
            rng ^= rng >> 17u;
            rng ^= rng << 5u;
            uint32_t sel = rng % 16u;
            if (sel == 0u) buf[i] = (uint8_t)'/';
            else if (sel == 1u) buf[i] = (uint8_t)'\\';
            else if (sel == 2u) buf[i] = (uint8_t)'.';
            else if (sel == 3u) buf[i] = (uint8_t)':';
            else if (sel == 4u) buf[i] = (uint8_t)' ';
            else if (sel == 5u) buf[i] = (uint8_t)'\0';
            else if (sel == 6u) buf[i] = (uint8_t)(0x80u + (rng % 128u));
            else buf[i] = (uint8_t)('a' + (rng % 26u));
        }
        run_fuzz_input(buf, len);

        /* Monotonic check: if CROSS_STRICT passes, POSIX_BYTES & NTFS & APFS must also pass prepare */
        arcx_path_input in;
        arcx_path_input_init(&in, buf, len, 0u);
        arcx_prepared_path *p_cross = NULL;
        arcx_error *err = NULL;
        if (arcx_prepared_path_create(&in, ARCX_PATH_POLICY_CROSS_STRICT, NULL, &p_cross, &err) == ARCX_STATUS_OK) {
            arcx_prepared_path *p_other = NULL;
            for (int p = 1; p <= 3; p++) {
                ASSERT_TRUE(arcx_prepared_path_create(
                    &in, (arcx_path_policy)p, NULL, &p_other, &err) == ARCX_STATUS_OK);
                arcx_prepared_path_destroy(p_other);
            }
            arcx_prepared_path_destroy(p_cross);
        } else {
            arcx_error_free(err);
        }
    }

    /* Check reproducible fuzz regression corpus entries inline (all 7 seeds) */
    static const struct { const uint8_t bytes[20]; size_t len; } corpus[] = {
        { { 0x00u }, 1u },
        { { '/', '/', '/', '/', 0xC0u, 0xAFu }, 6u },
        { { 'C', 'O', 'M', 0xC2u, 0xB2u, '.', 't', 'x', 't' }, 9u },
        { { 'a', '/', 0x1Bu, '[', '3', '1', 'm', 'b' }, 8u },
        { { 'd', '/', 0xEDu, 0xA0u, 0x80u, '/', 0xFFu }, 7u },
        { { 'd', 'i', 'r', '/', 'c', 'a', 'f', 'e', 0xCCu, 0x81u, '.', 't', 'x', 't' }, 14u },
        { { 'p', 'k', 'g', '/', '/', '/', 's', 'u', 'b', '/', '/', '/' }, 12u }
    };
    for (size_t i = 0u; i < sizeof(corpus) / sizeof(corpus[0]); i++) {
        run_fuzz_input(corpus[i].bytes, corpus[i].len);
    }
}

int main(void) {
    test_oom_all_parser_points();
    test_deep_tree_and_limits();
    test_bidirectional_dir_file_and_unicode_edges();
    test_subcode_mapping_completeness();
    test_property_and_deterministic_fuzz();
    printf("[Unit P1-02B] test_path_security_fuzz PASS\n");
    return 0;
}
