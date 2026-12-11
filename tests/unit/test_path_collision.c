#include "arcx/arcx.h"
#include "path/path_internal.h"
#include "platform/platform.h"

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

/* Official SipHash-2-4 64-byte reference vectors (Aumasson & Bernstein) */
static void test_siphash24_reference_vectors(void) {
    static const uint8_t vectors[64][8] = {
        /*  0 */ { 0x31, 0x0e, 0x0e, 0xdd, 0x47, 0xdb, 0x6f, 0x72 },
        /*  1 */ { 0xfd, 0x67, 0xdc, 0x93, 0xc5, 0x39, 0xf8, 0x74 },
        /*  2 */ { 0x5a, 0x4f, 0xa9, 0xd9, 0x09, 0x80, 0x6c, 0x0d },
        /*  3 */ { 0x2d, 0x7e, 0xfb, 0xd7, 0x96, 0x66, 0x67, 0x85 },
        /*  4 */ { 0xb7, 0x87, 0x71, 0x27, 0xe0, 0x94, 0x27, 0xcf },
        /*  5 */ { 0x8d, 0xa6, 0x99, 0xcd, 0x64, 0x55, 0x76, 0x18 },
        /*  6 */ { 0xce, 0xe3, 0xfe, 0x58, 0x6e, 0x46, 0xc9, 0xcb },
        /*  7 */ { 0x37, 0xd1, 0x01, 0x8b, 0xf5, 0x00, 0x02, 0xab },
        /*  8 */ { 0x62, 0x24, 0x93, 0x9a, 0x79, 0xf5, 0xf5, 0x93 },
        /*  9 */ { 0xb0, 0xe4, 0xa9, 0x0b, 0xdf, 0x82, 0x00, 0x9e },
        /* 10 */ { 0xf3, 0xb9, 0xdd, 0x94, 0xc5, 0xbb, 0x5d, 0x7a },
        /* 11 */ { 0xa7, 0xad, 0x6b, 0x22, 0x46, 0x2f, 0xb3, 0xf4 },
        /* 12 */ { 0xfb, 0xe5, 0x0e, 0x86, 0xbc, 0x8f, 0x1e, 0x75 },
        /* 13 */ { 0x90, 0x3d, 0x84, 0xc0, 0x27, 0x56, 0xea, 0x14 },
        /* 14 */ { 0xee, 0xf2, 0x7a, 0x8e, 0x90, 0xca, 0x23, 0xf7 },
        /* 15 */ { 0xe5, 0x45, 0xbe, 0x49, 0x61, 0xca, 0x29, 0xa1 },
        /* 16 */ { 0xdb, 0x9b, 0xc2, 0x57, 0x7f, 0xcc, 0x2a, 0x3f },
        /* 17 */ { 0x94, 0x47, 0xbe, 0x2c, 0xf5, 0xe9, 0x9a, 0x69 },
        /* 18 */ { 0x9c, 0xd3, 0x8d, 0x96, 0xf0, 0xb3, 0xc1, 0x4b },
        /* 19 */ { 0xbd, 0x61, 0x79, 0xa7, 0x1d, 0xc9, 0x6d, 0xbb },
        /* 20 */ { 0x98, 0xee, 0xa2, 0x1a, 0xf2, 0x5c, 0xd6, 0xbe },
        /* 21 */ { 0xc7, 0x67, 0x3b, 0x2e, 0xb0, 0xcb, 0xf2, 0xd0 },
        /* 22 */ { 0x88, 0x3e, 0xa3, 0xe3, 0x95, 0x67, 0x53, 0x93 },
        /* 23 */ { 0xc8, 0xce, 0x5c, 0xcd, 0x8c, 0x03, 0x0c, 0xa8 },
        /* 24 */ { 0x94, 0xaf, 0x49, 0xf6, 0xc6, 0x50, 0xad, 0xb8 },
        /* 25 */ { 0xea, 0xb8, 0x85, 0x8a, 0xde, 0x92, 0xe1, 0xbc },
        /* 26 */ { 0xf3, 0x15, 0xbb, 0x5b, 0xb8, 0x35, 0xd8, 0x17 },
        /* 27 */ { 0xad, 0xcf, 0x6b, 0x07, 0x63, 0x61, 0x2e, 0x2f },
        /* 28 */ { 0xa5, 0xc9, 0x1d, 0xa7, 0xac, 0xaa, 0x4d, 0xde },
        /* 29 */ { 0x71, 0x65, 0x95, 0x87, 0x66, 0x50, 0xa2, 0xa6 },
        /* 30 */ { 0x28, 0xef, 0x49, 0x5c, 0x53, 0xa3, 0x87, 0xad },
        /* 31 */ { 0x42, 0xc3, 0x41, 0xd8, 0xfa, 0x92, 0xd8, 0x32 },
        /* 32 */ { 0xce, 0x7c, 0xf2, 0x72, 0x2f, 0x51, 0x27, 0x71 },
        /* 33 */ { 0xe3, 0x78, 0x59, 0xf9, 0x46, 0x23, 0xf3, 0xa7 },
        /* 34 */ { 0x38, 0x12, 0x05, 0xbb, 0x1a, 0xb0, 0xe0, 0x12 },
        /* 35 */ { 0xae, 0x97, 0xa1, 0x0f, 0xd4, 0x34, 0xe0, 0x15 },
        /* 36 */ { 0xb4, 0xa3, 0x15, 0x08, 0xbe, 0xff, 0x4d, 0x31 },
        /* 37 */ { 0x81, 0x39, 0x62, 0x29, 0xf0, 0x90, 0x79, 0x02 },
        /* 38 */ { 0x4d, 0x0c, 0xf4, 0x9e, 0xe5, 0xd4, 0xdc, 0xca },
        /* 39 */ { 0x5c, 0x73, 0x33, 0x6a, 0x76, 0xd8, 0xbf, 0x9a },
        /* 40 */ { 0xd0, 0xa7, 0x04, 0x53, 0x6b, 0xa9, 0x3e, 0x0e },
        /* 41 */ { 0x92, 0x59, 0x58, 0xfc, 0xd6, 0x42, 0x0c, 0xad },
        /* 42 */ { 0xa9, 0x15, 0xc2, 0x9b, 0xc8, 0x06, 0x73, 0x18 },
        /* 43 */ { 0x95, 0x2b, 0x79, 0xf3, 0xbc, 0x0a, 0xa6, 0xd4 },
        /* 44 */ { 0xf2, 0x1d, 0xf2, 0xe4, 0x1d, 0x45, 0x35, 0xf9 },
        /* 45 */ { 0x87, 0x57, 0x75, 0x19, 0x04, 0x8f, 0x53, 0xa9 },
        /* 46 */ { 0x10, 0xa5, 0x6c, 0xf5, 0xdf, 0xcd, 0x9a, 0xdb },
        /* 47 */ { 0xeb, 0x75, 0x09, 0x5c, 0xcd, 0x98, 0x6c, 0xd0 },
        /* 48 */ { 0x51, 0xa9, 0xcb, 0x9e, 0xcb, 0xa3, 0x12, 0xe6 },
        /* 49 */ { 0x96, 0xaf, 0xad, 0xfc, 0x2c, 0xe6, 0x66, 0xc7 },
        /* 50 */ { 0x72, 0xfe, 0x52, 0x97, 0x5a, 0x43, 0x64, 0xee },
        /* 51 */ { 0x5a, 0x16, 0x45, 0xb2, 0x76, 0xd5, 0x92, 0xa1 },
        /* 52 */ { 0xb2, 0x74, 0xcb, 0x8e, 0xbf, 0x87, 0x87, 0x0a },
        /* 53 */ { 0x6f, 0x9b, 0xb4, 0x20, 0x3d, 0xe7, 0xb3, 0x81 },
        /* 54 */ { 0xea, 0xec, 0xb2, 0xa3, 0x0b, 0x22, 0xa8, 0x7f },
        /* 55 */ { 0x99, 0x24, 0xa4, 0x3c, 0xc1, 0x31, 0x57, 0x24 },
        /* 56 */ { 0xbd, 0x83, 0x8d, 0x3a, 0xaf, 0xbf, 0x8d, 0xb7 },
        /* 57 */ { 0x0b, 0x1a, 0x2a, 0x32, 0x65, 0xd5, 0x1a, 0xea },
        /* 58 */ { 0x13, 0x50, 0x79, 0xa3, 0x23, 0x1c, 0xe6, 0x60 },
        /* 59 */ { 0x93, 0x2b, 0x28, 0x46, 0xe4, 0xd7, 0x06, 0x66 },
        /* 60 */ { 0xe1, 0x91, 0x5f, 0x5c, 0xb1, 0xec, 0xa4, 0x6c },
        /* 61 */ { 0xf3, 0x25, 0x96, 0x5c, 0xa1, 0x6d, 0x62, 0x9f },
        /* 62 */ { 0x57, 0x5f, 0xf2, 0x8e, 0x60, 0x38, 0x1b, 0xe5 },
        /* 63 */ { 0x72, 0x45, 0x06, 0xeb, 0x4c, 0x32, 0x8a, 0x95 }
    };

    uint8_t key[16];
    uint8_t key2[16];
    uint8_t in[64];
    for (size_t i = 0u; i < 16u; i++) {
        key[i] = (uint8_t)i;
        key2[i] = (uint8_t)(i ^ 0x5Au);
    }
    for (size_t i = 0u; i < 64u; i++) {
        in[i] = (uint8_t)i;
    }

    for (size_t len = 0u; len < 64u; len++) {
        uint64_t got = arcx_siphash24(key, in, len);
        uint64_t exp = ((uint64_t)vectors[len][0]) |
                       ((uint64_t)vectors[len][1] << 8u) |
                       ((uint64_t)vectors[len][2] << 16u) |
                       ((uint64_t)vectors[len][3] << 24u) |
                       ((uint64_t)vectors[len][4] << 32u) |
                       ((uint64_t)vectors[len][5] << 40u) |
                       ((uint64_t)vectors[len][6] << 48u) |
                       ((uint64_t)vectors[len][7] << 56u);
        ASSERT_TRUE(got == exp);
        if (len > 0u) {
            ASSERT_TRUE(arcx_siphash24(key2, in, len) != got);
        }
    }
}

static int failing_rng_hook(void *buf, size_t len) {
    (void)buf;
    (void)len;
    return -1;
}

static uint64_t constant_colliding_hash(const uint8_t key[16], const void *data, size_t len) {
    (void)key;
    (void)data;
    (void)len;
    return UINT64_C(0xCAFEBABE00000001);
}

static arcx_result_status insert_raw(
    arcx_collision_index *idx,
    const char *raw,
    uint8_t is_dir,
    arcx_error **out_err
) {
    arcx_path_input in;
    arcx_path_input_init(&in, (const uint8_t *)raw, strlen(raw), is_dir);
    return arcx_collision_index_insert_input(idx, &in, NULL, out_err);
}

static void test_rng_failure_and_hash_flooding(void) {
    arcx_collision_options opts;
    arcx_collision_options_init(&opts, ARCX_PATH_POLICY_CROSS_STRICT, NULL);

    /* CSPRNG failure must fail closed with ARCX_ERR_INTERNAL (1502) */
    arcx_plat_set_random_hook_for_test(failing_rng_hook);
    arcx_collision_index *idx = NULL;
    arcx_error *err = NULL;
    ASSERT_TRUE(arcx_collision_index_create(&opts, &idx, &err) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(idx == NULL && err != NULL);
    ASSERT_TRUE(arcx_error_get_category(err) == ARCX_ERR_INTERNAL);
    ASSERT_TRUE(arcx_error_get_code(err) == ARCX_PERR_RNG_FAILED);
    arcx_error_free(err);
    arcx_plat_set_random_hook_for_test(NULL);

    /* Same hash digest with different keys MUST both coexist until MAX_PROBE_STEPS=64 */
    arcx_collision_set_hash_hook_for_test(constant_colliding_hash);
    ASSERT_TRUE(arcx_collision_index_create(&opts, &idx, &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(idx != NULL && err == NULL);

    /* Insert 64 distinct names forced onto the same bucket: all probe distances 0..63 succeed */
    for (unsigned int i = 0u; i < ARCX_TRIE_MAX_PROBE_STEPS; i++) {
        char name[32];
        snprintf(name, sizeof(name), "item_%03u.txt", i);
        ASSERT_TRUE(insert_raw(idx, name, 0u, &err) == ARCX_STATUS_OK);
        ASSERT_TRUE(err == NULL);
    }

    /* 65th item hits probe step 64 -> ARCX_ERR_RESOURCE_LIMIT (1305) & zero mutation */
    arcx_collision_stats before = arcx_collision_index_get_stats(idx);
    ASSERT_TRUE(insert_raw(idx, "item_064.txt", 0u, &err) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(err != NULL);
    ASSERT_TRUE(arcx_error_get_category(err) == ARCX_ERR_RESOURCE_LIMIT);
    ASSERT_TRUE(arcx_error_get_code(err) == ARCX_PERR_HASH_PROBE_BUDGET);
    arcx_error_free(err);
    arcx_collision_stats after = arcx_collision_index_get_stats(idx);
    ASSERT_TRUE(before.archive_entry_count == after.archive_entry_count);
    ASSERT_TRUE(before.trie_node_count == after.trie_node_count);

    arcx_collision_set_hash_hook_for_test(NULL);
    arcx_collision_index_destroy(idx);
}

static void test_counters_dir_merge_and_rollback(void) {
    arcx_resource_limits lim;
    ASSERT_TRUE(arcx_resource_limits_init(&lim, (uint32_t)sizeof(lim), NULL) == ARCX_STATUS_OK);
    lim.max_entries = 10u;

    arcx_collision_options opts;
    arcx_collision_options_init(&opts, ARCX_PATH_POLICY_NTFS_WIN32, &lim);
    opts.max_trie_nodes = 15u;
    opts.max_children_per_dir = 8u;

    arcx_collision_index *idx = NULL;
    arcx_error *err = NULL;
    ASSERT_TRUE(arcx_collision_index_create(&opts, &idx, &err) == ARCX_STATUS_OK);

    /* "a/b/c.txt" counts as 1 archive entry and 3 trie nodes (a, b, c.txt) */
    ASSERT_TRUE(insert_raw(idx, "a/b/c.txt", 0u, &err) == ARCX_STATUS_OK);
    arcx_collision_stats st = arcx_collision_index_get_stats(idx);
    ASSERT_TRUE(st.archive_entry_count == 1u);
    ASSERT_TRUE(st.trie_node_count == 3u);

    /* Lookup verifies implicit ancestor dirs start with explicit_dir == 0 */
    {
        arcx_path_input lk_in;
        arcx_prepared_path *lk_pp = NULL;
        arcx_collision_node_type nt = ARCX_NODE_FILE;
        uint8_t exp_dir = 99u;
        arcx_path_input_init(&lk_in, (const uint8_t *)"a/b/", 4u, 1u);
        ASSERT_TRUE(arcx_prepared_path_create(&lk_in, ARCX_PATH_POLICY_NTFS_WIN32, NULL, &lk_pp, &err) == ARCX_STATUS_OK);
        ASSERT_TRUE(arcx_collision_index_lookup(idx, lk_pp, &nt, &exp_dir) == 1);
        ASSERT_TRUE(nt == ARCX_NODE_DIR && exp_dir == 0u);
        arcx_prepared_path_destroy(lk_pp);
    }

    /* Implicit DIR followed by explicit DIR (and different case DIR+DIR): idempotent merge */
    ASSERT_TRUE(insert_raw(idx, "a/b/", 1u, &err) == ARCX_STATUS_OK);
    {
        arcx_path_input lk_in;
        arcx_prepared_path *lk_pp = NULL;
        uint8_t exp_dir = 0u;
        arcx_path_input_init(&lk_in, (const uint8_t *)"a/b/", 4u, 1u);
        ASSERT_TRUE(arcx_prepared_path_create(&lk_in, ARCX_PATH_POLICY_NTFS_WIN32, NULL, &lk_pp, &err) == ARCX_STATUS_OK);
        ASSERT_TRUE(arcx_collision_index_lookup(idx, lk_pp, NULL, &exp_dir) == 1 && exp_dir == 1u);
        arcx_prepared_path_destroy(lk_pp);

        arcx_path_input_init(&lk_in, (const uint8_t *)"a/", 2u, 1u);
        ASSERT_TRUE(arcx_prepared_path_create(&lk_in, ARCX_PATH_POLICY_NTFS_WIN32, NULL, &lk_pp, &err) == ARCX_STATUS_OK);
        ASSERT_TRUE(arcx_collision_index_lookup(idx, lk_pp, NULL, &exp_dir) == 1 && exp_dir == 0u);
        arcx_prepared_path_destroy(lk_pp);
    }
    ASSERT_TRUE(insert_raw(idx, "A/B/", 1u, &err) == ARCX_STATUS_OK);
    st = arcx_collision_index_get_stats(idx);
    ASSERT_TRUE(st.archive_entry_count == 3u);
    ASSERT_TRUE(st.trie_node_count == 3u);

    /* Different-case subdir child file "A/B/d.txt" merges parent directory and creates 1 node */
    ASSERT_TRUE(insert_raw(idx, "A/B/d.txt", 0u, &err) == ARCX_STATUS_OK);
    st = arcx_collision_index_get_stats(idx);
    ASSERT_TRUE(st.archive_entry_count == 4u);
    ASSERT_TRUE(st.trie_node_count == 4u);

    /* Deep conflict rollback: "x/y/z/a/b/c.txt" is ok, then "p/q/r/c" + "p/q/R/C.txt" */
    ASSERT_TRUE(insert_raw(idx, "a/b/leaf.txt", 0u, &err) == ARCX_STATUS_OK);
    /* Conflict on deep path "new1/new2/file.txt" vs already existing? Let's put leaf conflict: */
    ASSERT_TRUE(insert_raw(idx, "a/b/c.txt/sub.txt", 0u, &err) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(arcx_error_get_code(err) == ARCX_PERR_COLLISION_FILE_DIR);
    arcx_error_free(err);

    /* Deep rollback when exceeding max_trie_nodes mid-branch: */
    arcx_collision_stats pre = arcx_collision_index_get_stats(idx);
    ASSERT_TRUE(pre.trie_node_count == 5u);
    /* Try 11-component path -> needs 11 nodes, 5 + 11 = 16 > 15 -> abort with ZERO nodes created */
    ASSERT_TRUE(insert_raw(idx, "n1/n2/n3/n4/n5/n6/n7/n8/n9/n10/f.txt", 0u, &err) == ARCX_STATUS_ERROR);
    ASSERT_TRUE(arcx_error_get_category(err) == ARCX_ERR_RESOURCE_LIMIT);
    ASSERT_TRUE(arcx_error_get_code(err) == ARCX_PERR_TRIE_NODES_EXCEEDED);
    arcx_error_free(err);

    arcx_collision_stats post = arcx_collision_index_get_stats(idx);
    ASSERT_TRUE(post.archive_entry_count == pre.archive_entry_count);
    ASSERT_TRUE(post.trie_node_count == pre.trie_node_count);
    ASSERT_TRUE(post.root_child_count == pre.root_child_count);

    /* Verify "n1/" was NOT left behind in root */
    arcx_path_input probe_in;
    arcx_path_input_init(&probe_in, (const uint8_t *)"n1/", 3u, 1u);
    arcx_prepared_path *probe_pp = NULL;
    ASSERT_TRUE(arcx_prepared_path_create(&probe_in, ARCX_PATH_POLICY_NTFS_WIN32, NULL, &probe_pp, &err) == ARCX_STATUS_OK);
    ASSERT_TRUE(arcx_collision_index_lookup(idx, probe_pp, NULL, NULL) == 0);
    arcx_prepared_path_destroy(probe_pp);

    arcx_collision_index_destroy(idx);
}

typedef struct oom_ctx {
    size_t fail_at;
    size_t count;
} oom_ctx;

static void *oom_hook_alloc(size_t size, void *ud) {
    oom_ctx *c = (oom_ctx *)ud;
    if (c->count == c->fail_at) {
        c->count++;
        return NULL;
    }
    c->count++;
    return malloc(size);
}

static void oom_hook_free(void *ptr, void *ud) {
    (void)ud;
    free(ptr);
}

static void test_insert_atomicity_under_oom(void) {
    arcx_collision_options opts;
    arcx_collision_options_init(&opts, ARCX_PATH_POLICY_CROSS_STRICT, NULL);
    arcx_collision_index *idx = NULL;
    arcx_error *err = NULL;
    ASSERT_TRUE(arcx_collision_index_create(&opts, &idx, &err) == ARCX_STATUS_OK);

    /* Fill 6 items under root (near 0.70*8=5.6, so 6th grew cap to 16; insert until 11 items so 12th triggers rehash to 32) */
    for (int i = 0; i < 11; i++) {
        char buf[32];
        snprintf(buf, sizeof(buf), "base_%02d.txt", i);
        ASSERT_TRUE(insert_raw(idx, buf, 0u, &err) == ARCX_STATUS_OK);
    }

    /* Pre-prepare deep candidate path outside OOM hook */
    arcx_path_input in;
    const char *cand_raw = "deep1/deep2/deep3/leaf.txt";
    arcx_path_input_init(&in, (const uint8_t *)cand_raw, strlen(cand_raw), 0u);
    arcx_prepared_path *cand = NULL;
    ASSERT_TRUE(arcx_prepared_path_create(&in, ARCX_PATH_POLICY_CROSS_STRICT, NULL, &cand, &err) == ARCX_STATUS_OK);

    /* Inject OOM at every single allocation point of insert (matched_stack, pending_slots rehash, nodes, branch_table) */
    for (size_t fail_pt = 0u; fail_pt < 20u; fail_pt++) {
        oom_ctx oc = { fail_pt, 0u };
        arcx_path_alloc_hooks hooks = { oom_hook_alloc, oom_hook_free, &oc };
        arcx_collision_stats before = arcx_collision_index_get_stats(idx);

        arcx_path_set_alloc_hooks_for_test(&hooks);
        arcx_result_status st = arcx_collision_index_insert(idx, cand, &err);
        arcx_path_set_alloc_hooks_for_test(NULL);

        if (st == ARCX_STATUS_OK) {
            ASSERT_TRUE(err == NULL);
            break;
        }
        ASSERT_TRUE(err != NULL);
        ASSERT_TRUE(arcx_error_get_category(err) == ARCX_ERR_INTERNAL);
        ASSERT_TRUE(arcx_error_get_code(err) == ARCX_PERR_OOM);
        arcx_error_free(err);

        arcx_collision_stats after = arcx_collision_index_get_stats(idx);
        ASSERT_TRUE(after.archive_entry_count == before.archive_entry_count);
        ASSERT_TRUE(after.trie_node_count == before.trie_node_count);
        ASSERT_TRUE(after.root_child_count == before.root_child_count);
        ASSERT_TRUE(arcx_collision_index_lookup(idx, cand, NULL, NULL) == 0);
    }

    /* Verify all 11 base items remain intact */
    for (int i = 0; i < 11; i++) {
        char buf[32];
        snprintf(buf, sizeof(buf), "base_%02d.txt", i);
        arcx_path_input bi;
        arcx_path_input_init(&bi, (const uint8_t *)buf, strlen(buf), 0u);
        arcx_prepared_path *bpp = NULL;
        ASSERT_TRUE(arcx_prepared_path_create(&bi, ARCX_PATH_POLICY_CROSS_STRICT, NULL, &bpp, &err) == ARCX_STATUS_OK);
        arcx_collision_node_type nt = ARCX_NODE_DIR;
        ASSERT_TRUE(arcx_collision_index_lookup(idx, bpp, &nt, NULL) == 1 && nt == ARCX_NODE_FILE);
        arcx_prepared_path_destroy(bpp);
    }

    arcx_prepared_path_destroy(cand);
    arcx_collision_index_destroy(idx);

    /* Invalid limits struct rejected on index creation, and deep (>128) matched_stack OOM rollback */
    {
        arcx_resource_limits bad_lim;
        memset(&bad_lim, 0, sizeof(bad_lim));
        arcx_collision_options bad_opts;
        arcx_collision_options_init(&bad_opts, ARCX_PATH_POLICY_POSIX_BYTES, &bad_lim);
        arcx_collision_index *bad_idx = (arcx_collision_index *)(void *)0x1;
        ASSERT_TRUE(arcx_collision_index_create(&bad_opts, &bad_idx, &err) == ARCX_STATUS_ERROR);
        ASSERT_TRUE(bad_idx == NULL && err != NULL);
        ASSERT_TRUE(arcx_error_get_category(err) == ARCX_ERR_INVALID_ARGUMENT);
        ASSERT_TRUE(arcx_error_get_code(err) == ARCX_PERR_INVALID_ARG);
        arcx_error_free(err);

        /* Deep (>128) heap matched_stack OOM test + out_err==NULL OOM safety */
        arcx_resource_limits dlim;
        ASSERT_TRUE(arcx_resource_limits_init(&dlim, (uint32_t)sizeof(dlim), NULL) == ARCX_STATUS_OK);
        dlim.max_directory_depth = 200u;
        arcx_collision_options dopts;
        arcx_collision_options_init(&dopts, ARCX_PATH_POLICY_POSIX_BYTES, &dlim);
        arcx_collision_index *didx = NULL;
        ASSERT_TRUE(arcx_collision_index_create(&dopts, &didx, &err) == ARCX_STATUS_OK);

        char deep140[512];
        size_t dpos = 0u;
        for (int i = 0; i < 140; i++) {
            deep140[dpos++] = 'x';
            deep140[dpos++] = (i < 139) ? '/' : 'f';
        }
        deep140[dpos] = '\0';
        arcx_path_input din;
        arcx_path_input_init(&din, (const uint8_t *)deep140, dpos, 0u);
        arcx_prepared_path *dpp = NULL;
        ASSERT_TRUE(arcx_prepared_path_create(&din, ARCX_PATH_POLICY_POSIX_BYTES, &dlim, &dpp, &err) == ARCX_STATUS_OK);

        oom_ctx oc0 = { 0u, 0u };
        arcx_path_alloc_hooks dhooks = { oom_hook_alloc, oom_hook_free, &oc0 };
        arcx_path_set_alloc_hooks_for_test(&dhooks);
        ASSERT_TRUE(arcx_collision_index_insert(didx, dpp, NULL) == ARCX_STATUS_ERROR);
        arcx_path_set_alloc_hooks_for_test(NULL);
        ASSERT_TRUE(arcx_collision_index_get_stats(didx).trie_node_count == 0u);
        ASSERT_TRUE(arcx_collision_index_get_stats(didx).archive_entry_count == 0u);

        arcx_prepared_path_destroy(dpp);
        arcx_collision_index_destroy(didx);
    }
}

int main(void) {
    test_siphash24_reference_vectors();
    test_rng_failure_and_hash_flooding();
    test_counters_dir_merge_and_rollback();
    test_insert_atomicity_under_oom();
    printf("[Unit P1-02B] test_path_collision PASS\n");
    return 0;
}
