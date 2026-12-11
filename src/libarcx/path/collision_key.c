#include "path/path_internal.h"
#include "arcx/context.h"
#include "platform/platform.h"

#include <utf8proc.h>

#include <stdlib.h>
#include <string.h>

#define ARCX_RH_INIT_CAP ((size_t)8u)

struct arcx_trie_node;

typedef struct arcx_rh_slot {
    uint64_t hash;
    struct arcx_trie_node *node;
} arcx_rh_slot;

typedef struct arcx_rh_table {
    arcx_rh_slot *slots;
    size_t cap;
    size_t count;
} arcx_rh_table;

typedef struct arcx_trie_node {
    char *key;
    size_t key_len;
    uint8_t *raw_comp;
    size_t raw_comp_len;
    arcx_collision_node_type node_type;
    uint8_t explicit_dir;
    arcx_rh_table children;
    struct arcx_trie_node *teardown_next;
} arcx_trie_node;

struct arcx_collision_index {
    uint8_t seed[16];
    arcx_path_policy profile;
    arcx_path_syntax_policy syntax_policy;
    arcx_path_collision_policy collision_policy;
    arcx_resource_limits limits;
    uint64_t archive_entry_count;
    size_t trie_node_count;
    size_t max_trie_nodes;
    size_t max_children_per_dir;
    arcx_trie_node *root;
};

static arcx_collision_hash_fn g_collision_hash_hook = NULL;

void arcx_collision_set_hash_hook_for_test(arcx_collision_hash_fn fn) {
    g_collision_hash_hook = fn;
}

static uint64_t arcx_rotl64(uint64_t x, unsigned int b) {
    return (x << b) | (x >> (64u - b));
}

static uint64_t arcx_load_le64(const uint8_t *p) {
    return ((uint64_t)p[0]) |
           ((uint64_t)p[1] << 8u) |
           ((uint64_t)p[2] << 16u) |
           ((uint64_t)p[3] << 24u) |
           ((uint64_t)p[4] << 32u) |
           ((uint64_t)p[5] << 40u) |
           ((uint64_t)p[6] << 48u) |
           ((uint64_t)p[7] << 56u);
}

#define ARCX_SIPROUND() \
    do { \
        v0 += v1; v1 = arcx_rotl64(v1, 13u); v1 ^= v0; v0 = arcx_rotl64(v0, 32u); \
        v2 += v3; v3 = arcx_rotl64(v3, 16u); v3 ^= v2; \
        v0 += v3; v3 = arcx_rotl64(v3, 21u); v3 ^= v0; \
        v2 += v1; v1 = arcx_rotl64(v1, 17u); v1 ^= v2; v2 = arcx_rotl64(v2, 32u); \
    } while (0)

uint64_t arcx_siphash24(const uint8_t key[16], const void *data, size_t len) {
    const uint8_t *in = (const uint8_t *)data;
    uint64_t k0 = arcx_load_le64(key);
    uint64_t k1 = arcx_load_le64(key + 8);
    uint64_t v0 = UINT64_C(0x736f6d6570736575) ^ k0;
    uint64_t v1 = UINT64_C(0x646f72616e646f6d) ^ k1;
    uint64_t v2 = UINT64_C(0x6c7967656e657261) ^ k0;
    uint64_t v3 = UINT64_C(0x7465646279746573) ^ k1;

    size_t blocks = len / 8u;
    const uint8_t *end = in + (blocks * 8u);
    uint64_t b = ((uint64_t)len) << 56u;

    for (; in != end; in += 8) {
        uint64_t m = arcx_load_le64(in);
        v3 ^= m;
        ARCX_SIPROUND();
        ARCX_SIPROUND();
        v0 ^= m;
    }

    size_t rem = len & 7u;
    for (size_t i = 0u; i < rem; i++) {
        b |= ((uint64_t)in[i]) << (8u * i);
    }

    v3 ^= b;
    ARCX_SIPROUND();
    ARCX_SIPROUND();
    v0 ^= b;

    v2 ^= UINT64_C(0xff);
    ARCX_SIPROUND();
    ARCX_SIPROUND();
    ARCX_SIPROUND();
    ARCX_SIPROUND();

    return v0 ^ v1 ^ v2 ^ v3;
}

static uint64_t arcx_hash_component_key(const arcx_collision_index *idx, const char *key, size_t len) {
    if (g_collision_hash_hook != NULL) {
        return g_collision_hash_hook(idx->seed, key, len);
    }
    return arcx_siphash24(idx->seed, key, len);
}

static size_t arcx_rh_probe_dist(size_t slot_idx, uint64_t hash, size_t mask) {
    size_t home = (size_t)(hash & (uint64_t)mask);
    return (slot_idx - home) & mask;
}

static arcx_trie_node *arcx_rh_lookup(
    const arcx_rh_table *tbl,
    uint64_t hash,
    const char *key,
    size_t key_len
) {
    if (tbl == NULL || tbl->slots == NULL || tbl->cap == 0u || tbl->count == 0u) {
        return NULL;
    }
    size_t mask = tbl->cap - 1u;
    size_t idx = (size_t)(hash & (uint64_t)mask);
    size_t dist = 0u;

    while (dist < ARCX_TRIE_MAX_PROBE_STEPS && dist < tbl->cap) {
        const arcx_rh_slot *slot = &tbl->slots[idx];
        if (slot->node == NULL) {
            return NULL;
        }
        size_t ex_dist = arcx_rh_probe_dist(idx, slot->hash, mask);
        if (dist > ex_dist) {
            return NULL;
        }
        if (slot->hash == hash &&
            slot->node->key_len == key_len &&
            (key_len == 0u || memcmp(slot->node->key, key, key_len) == 0)) {
            return slot->node;
        }
        idx = (idx + 1u) & mask;
        dist++;
    }
    return NULL;
}

/* Read-only simulation verifying whether inserting `hash` stays strictly < MAX_PROBE_STEPS. */
static int arcx_rh_dry_run_check(const arcx_rh_table *tbl, uint64_t hash) {
    if (tbl->slots == NULL || tbl->cap == 0u) {
        return 0;
    }
    size_t mask = tbl->cap - 1u;
    size_t idx = (size_t)(hash & (uint64_t)mask);
    size_t cur_dist = 0u;
    uint64_t cur_hash = hash;

    for (size_t step = 0u; step < tbl->cap; step++) {
        if (cur_dist >= ARCX_TRIE_MAX_PROBE_STEPS) {
            return -1;
        }
        const arcx_rh_slot *slot = &tbl->slots[idx];
        if (slot->node == NULL) {
            return 0;
        }
        size_t ex_dist = arcx_rh_probe_dist(idx, slot->hash, mask);
        if (cur_dist > ex_dist) {
            /* Displace `ex` without writing to table, continuing simulation with `ex`. */
            cur_hash = slot->hash;
            cur_dist = ex_dist;
        }
        (void)cur_hash;
        idx = (idx + 1u) & mask;
        cur_dist++;
    }
    return -1;
}

/* Raw Robin Hood insert into `slots` of capacity `cap`; assumes dry-run / probe budget checked. */
static int arcx_rh_raw_insert(
    arcx_rh_slot *slots,
    size_t cap,
    uint64_t hash,
    arcx_trie_node *node
) {
    size_t mask = cap - 1u;
    size_t idx = (size_t)(hash & (uint64_t)mask);
    size_t cur_dist = 0u;
    uint64_t cur_hash = hash;
    arcx_trie_node *cur_node = node;

    for (size_t step = 0u; step < cap; step++) {
        if (cur_dist >= ARCX_TRIE_MAX_PROBE_STEPS) {
            return -1;
        }
        arcx_rh_slot *slot = &slots[idx];
        if (slot->node == NULL) {
            slot->hash = cur_hash;
            slot->node = cur_node;
            return 0;
        }
        size_t ex_dist = arcx_rh_probe_dist(idx, slot->hash, mask);
        if (cur_dist > ex_dist) {
            uint64_t tmp_h = slot->hash;
            arcx_trie_node *tmp_n = slot->node;
            slot->hash = cur_hash;
            slot->node = cur_node;
            cur_hash = tmp_h;
            cur_node = tmp_n;
            cur_dist = ex_dist;
        }
        idx = (idx + 1u) & mask;
        cur_dist++;
    }
    return -1;
}

static int arcx_rh_needs_grow(const arcx_rh_table *tbl) {
    if (tbl->cap == 0u || tbl->slots == NULL) {
        return 1;
    }
    if (tbl->count > (SIZE_MAX / 10u) - 1u || tbl->cap > SIZE_MAX / 7u) {
        return 1;
    }
    /* Trigger rehash at load factor > 0.70 */
    return ((tbl->count + 1u) * 10u) > (tbl->cap * 7u);
}

static arcx_trie_node *arcx_trie_node_create(
    const char *key,
    size_t key_len,
    const uint8_t *raw_comp,
    size_t raw_comp_len,
    arcx_collision_node_type node_type,
    uint8_t explicit_dir
) {
    if (key_len > SIZE_MAX - 1u || raw_comp_len > SIZE_MAX - 1u) {
        return NULL;
    }
    arcx_trie_node *node = (arcx_trie_node *)arcx_path_calloc(1u, sizeof(*node));
    if (node == NULL) {
        return NULL;
    }
    node->node_type = node_type;
    node->explicit_dir = explicit_dir;

    node->key = (char *)arcx_path_malloc(key_len + 1u);
    if (node->key == NULL) {
        arcx_path_free_mem(node);
        return NULL;
    }
    if (key_len > 0u) {
        memcpy(node->key, key, key_len);
    }
    node->key[key_len] = '\0';
    node->key_len = key_len;

    node->raw_comp = (uint8_t *)arcx_path_malloc(raw_comp_len + 1u);
    if (node->raw_comp == NULL) {
        arcx_path_free_mem(node->key);
        arcx_path_free_mem(node);
        return NULL;
    }
    if (raw_comp_len > 0u) {
        memcpy(node->raw_comp, raw_comp, raw_comp_len);
    }
    node->raw_comp[raw_comp_len] = 0u;
    node->raw_comp_len = raw_comp_len;

    return node;
}

static void arcx_trie_free_subtree_iterative(arcx_trie_node *root) {
    if (root == NULL) {
        return;
    }
    arcx_trie_node *head = root;
    head->teardown_next = NULL;

    while (head != NULL) {
        arcx_trie_node *cur = head;
        head = cur->teardown_next;
        if (cur->children.slots != NULL) {
            for (size_t s = 0u; s < cur->children.cap; s++) {
                arcx_trie_node *ch = cur->children.slots[s].node;
                if (ch != NULL) {
                    ch->teardown_next = head;
                    head = ch;
                }
            }
            arcx_path_free_mem(cur->children.slots);
            cur->children.slots = NULL;
        }
        arcx_path_free_mem(cur->key);
        arcx_path_free_mem(cur->raw_comp);
        arcx_path_free_mem(cur);
    }
}

void arcx_collision_options_init(
    arcx_collision_options *opts,
    arcx_path_policy profile,
    const arcx_resource_limits *limits
) {
    if (opts == NULL) {
        return;
    }
    memset(opts, 0, sizeof(*opts));
    opts->struct_size = (uint32_t)sizeof(*opts);
    opts->version = ARCX_API_DRAFT_VERSION;
    opts->profile = profile;
    opts->limits = limits;
    opts->max_trie_nodes = ARCX_TRIE_DEFAULT_MAX_NODES;
    uint64_t eff_entries = (limits != NULL && limits->max_entries > 0u)
        ? limits->max_entries
        : UINT64_C(1000000);
    opts->max_children_per_dir = (eff_entries < (uint64_t)ARCX_TRIE_DEFAULT_MAX_CHILDREN)
        ? (size_t)eff_entries
        : ARCX_TRIE_DEFAULT_MAX_CHILDREN;
}

arcx_result_status arcx_collision_index_create(
    const arcx_collision_options *opts,
    arcx_collision_index **out_index,
    arcx_error **out_err
) {
    if (out_err != NULL) {
        *out_err = NULL;
    }
    if (out_index == NULL) {
        arcx_set_path_error_internal(
            out_err, ARCX_PERR_INVALID_ARG, "collision_index",
            "out_index", "NULL out_index pointer", ""
        );
        return ARCX_STATUS_ERROR;
    }
    *out_index = NULL;

    if (opts == NULL || opts->struct_size != (uint32_t)sizeof(*opts) ||
        opts->version != ARCX_API_DRAFT_VERSION) {
        arcx_set_path_error_internal(
            out_err, ARCX_PERR_INVALID_ARG, "collision_index",
            "opts", "Invalid arcx_collision_options structure", ""
        );
        return ARCX_STATUS_ERROR;
    }
    if (opts->limits != NULL &&
        (opts->limits->struct_size != (uint32_t)sizeof(*opts->limits) ||
         opts->limits->version != ARCX_API_DRAFT_VERSION)) {
        arcx_set_path_error_internal(
            out_err, ARCX_PERR_INVALID_ARG, "collision_index",
            "opts.limits", "Invalid arcx_resource_limits structure", ""
        );
        return ARCX_STATUS_ERROR;
    }

    arcx_path_syntax_policy syn_pol;
    arcx_path_collision_policy col_pol;
    if (arcx_path_resolve_policies(opts->profile, &syn_pol, &col_pol) != 0) {
        arcx_set_path_error_internal(
            out_err, ARCX_PERR_INVALID_ARG, "collision_index",
            "profile", "Invalid path policy profile", ""
        );
        return ARCX_STATUS_ERROR;
    }

    arcx_collision_index *idx = (arcx_collision_index *)arcx_path_calloc(1u, sizeof(*idx));
    if (idx == NULL) {
        arcx_set_path_error_internal(
            out_err, ARCX_PERR_OOM, "collision_index",
            "alloc", "Out of memory allocating collision index", ""
        );
        return ARCX_STATUS_ERROR;
    }

    /* Fail closed if OS CSPRNG cannot supply 128-bit SipHash key */
    if (arcx_plat_random_bytes(idx->seed, sizeof(idx->seed)) != 0) {
        arcx_path_free_mem(idx);
        arcx_set_path_error_internal(
            out_err, ARCX_PERR_RNG_FAILED, "collision_hash",
            "csprng", "CSPRNG failure seeding SipHash-2-4 collision table", ""
        );
        return ARCX_STATUS_ERROR;
    }

    idx->profile = opts->profile;
    idx->syntax_policy = syn_pol;
    idx->collision_policy = col_pol;

    if (opts->limits != NULL) {
        idx->limits = *opts->limits;
        if (idx->limits.max_entries == 0u) {
            idx->limits.max_entries = UINT64_C(1000000);
        }
        if (idx->limits.max_path_length == 0u) {
            idx->limits.max_path_length = UINT32_C(4096);
        }
        if (idx->limits.max_directory_depth == 0u) {
            idx->limits.max_directory_depth = UINT32_C(128);
        }
    } else {
        (void)arcx_resource_limits_init(&idx->limits, (uint32_t)sizeof(idx->limits), NULL);
    }

    idx->max_trie_nodes = (opts->max_trie_nodes > 0u)
        ? opts->max_trie_nodes
        : ARCX_TRIE_DEFAULT_MAX_NODES;
    idx->max_children_per_dir = (opts->max_children_per_dir > 0u)
        ? opts->max_children_per_dir
        : ((idx->limits.max_entries < (uint64_t)ARCX_TRIE_DEFAULT_MAX_CHILDREN)
           ? (size_t)idx->limits.max_entries
           : ARCX_TRIE_DEFAULT_MAX_CHILDREN);

    idx->root = arcx_trie_node_create("", 0u, (const uint8_t *)"", 0u, ARCX_NODE_DIR, 1u);
    if (idx->root == NULL) {
        arcx_path_free_mem(idx);
        arcx_set_path_error_internal(
            out_err, ARCX_PERR_OOM, "collision_index",
            "root", "Out of memory allocating Trie root node", ""
        );
        return ARCX_STATUS_ERROR;
    }

    *out_index = idx;
    return ARCX_STATUS_OK;
}

static int arcx_classify_file_collision(
    const arcx_trie_node *const *matched_nodes,
    const arcx_prepared_path *path,
    int32_t *out_subcode
) {
    int all_raw_equal = 1;
    for (size_t i = 0u; i < path->comp_count; i++) {
        if (matched_nodes[i]->raw_comp_len != path->comps[i].raw_comp_len ||
            (path->comps[i].raw_comp_len > 0u &&
             memcmp(matched_nodes[i]->raw_comp,
                    path->comps[i].raw_comp,
                    path->comps[i].raw_comp_len) != 0)) {
            all_raw_equal = 0;
            break;
        }
    }
    if (all_raw_equal) {
        *out_subcode = ARCX_PERR_COLLISION_EXACT;
        return 0;
    }

    /* Check if differing component matches purely under canonical NFD decomposition */
    const utf8proc_option_t decomp_opts = (utf8proc_option_t)(
        (unsigned int)UTF8PROC_STABLE | (unsigned int)UTF8PROC_DECOMPOSE
    );
    for (size_t i = 0u; i < path->comp_count; i++) {
        if (matched_nodes[i]->raw_comp_len == path->comps[i].raw_comp_len &&
            memcmp(matched_nodes[i]->raw_comp,
                   path->comps[i].raw_comp,
                   path->comps[i].raw_comp_len) == 0) {
            continue;
        }
        utf8proc_uint8_t *na = NULL;
        utf8proc_uint8_t *nb = NULL;
        utf8proc_ssize_t la = utf8proc_map(
            (const utf8proc_uint8_t *)matched_nodes[i]->raw_comp,
            (utf8proc_ssize_t)matched_nodes[i]->raw_comp_len,
            &na,
            decomp_opts
        );
        if (la < 0) {
            if (na != NULL) {
                utf8proc_free(na);
            }
            if (la == UTF8PROC_ERROR_NOMEM) {
                return ARCX_PERR_OOM;
            }
            continue;
        }
        utf8proc_ssize_t lb = utf8proc_map(
            (const utf8proc_uint8_t *)path->comps[i].raw_comp,
            (utf8proc_ssize_t)path->comps[i].raw_comp_len,
            &nb,
            decomp_opts
        );
        if (lb < 0) {
            utf8proc_free(na);
            if (nb != NULL) {
                utf8proc_free(nb);
            }
            if (lb == UTF8PROC_ERROR_NOMEM) {
                return ARCX_PERR_OOM;
            }
            continue;
        }
        int eq_nfd = (la == lb && (la == 0 || memcmp(na, nb, (size_t)la) == 0));
        utf8proc_free(na);
        utf8proc_free(nb);
        if (eq_nfd) {
            *out_subcode = ARCX_PERR_COLLISION_UNICODE_NORM;
            return 0;
        }
    }

    *out_subcode = ARCX_PERR_COLLISION_CASE;
    return 0;
}

arcx_result_status arcx_collision_index_insert(
    arcx_collision_index *index,
    const arcx_prepared_path *path,
    arcx_error **out_err
) {
    if (out_err != NULL) {
        *out_err = NULL;
    }
    if (index == NULL || path == NULL || path->comp_count == 0u || path->comps == NULL) {
        arcx_set_path_error_internal(
            out_err, ARCX_PERR_INVALID_ARG, "collision_index",
            "args", "NULL or invalid argument passed to collision insert", ""
        );
        return ARCX_STATUS_ERROR;
    }
    if (path->profile != index->profile ||
        path->syntax_policy != index->syntax_policy ||
        path->collision_policy != index->collision_policy) {
        arcx_set_path_error_internal(
            out_err, ARCX_PERR_INVALID_ARG, "collision_index",
            "policy", "Prepared path policy does not match collision index policy", ""
        );
        return ARCX_STATUS_ERROR;
    }

    /* ---------------- Phase 1: Read-only Walk, Validation & Staging ---------------- */
    size_t max_d = path->comp_count;
    const arcx_trie_node *inline_stack[128];
    const arcx_trie_node **heap_stack = NULL;
    const arcx_trie_node **matched_stack = inline_stack;
    if (max_d > 128u) {
        heap_stack = (const arcx_trie_node **)arcx_path_calloc(max_d, sizeof(*heap_stack));
        if (heap_stack == NULL) {
            arcx_set_path_error_internal(
                out_err, ARCX_PERR_OOM, "collision_index",
                "matched_stack", "Out of memory during collision lookup", ""
            );
            return ARCX_STATUS_ERROR;
        }
        matched_stack = heap_stack;
    }

    arcx_trie_node *cur = index->root;
    arcx_trie_node *attach_parent = NULL;
    uint64_t attach_hash = 0u;
    size_t split_idx = max_d;

    for (size_t i = 0u; i < max_d; i++) {
        uint64_t h = arcx_hash_component_key(
            index, path->comps[i].coll_key, path->comps[i].coll_key_len
        );
        arcx_trie_node *child = arcx_rh_lookup(
            &cur->children, h, path->comps[i].coll_key, path->comps[i].coll_key_len
        );
        if (child == NULL) {
            split_idx = i;
            attach_parent = cur;
            attach_hash = h;
            break;
        }
        matched_stack[i] = child;
        if (i + 1u < max_d) {
            if (child->node_type == ARCX_NODE_FILE) {
                arcx_path_free_mem((void *)heap_stack);
                arcx_set_path_error_internal(
                    out_err, ARCX_PERR_COLLISION_FILE_DIR, "collision_index",
                    "ancestor", "Existing file blocks child entry path", path->display_utf8
                );
                return ARCX_STATUS_ERROR;
            }
            cur = child;
        } else {
            arcx_collision_node_type incoming_type = path->is_dir ? ARCX_NODE_DIR : ARCX_NODE_FILE;
            if (child->node_type != incoming_type) {
                arcx_path_free_mem((void *)heap_stack);
                arcx_set_path_error_internal(
                    out_err, ARCX_PERR_COLLISION_FILE_DIR, "collision_index",
                    "leaf", "File vs directory type conflict under same collision key", path->display_utf8
                );
                return ARCX_STATUS_ERROR;
            }
            if (child->node_type == ARCX_NODE_DIR) {
                /* DIR + DIR merge (idempotent exact, implicit->explicit, or same-key dir merge) */
                if (index->archive_entry_count >= index->limits.max_entries) {
                    arcx_path_free_mem((void *)heap_stack);
                    arcx_set_path_error_internal(
                        out_err, ARCX_PERR_ENTRIES_EXCEEDED, "collision_index",
                        "limits.max_entries", "Archive entry count exceeds max_entries limit", path->display_utf8
                    );
                    return ARCX_STATUS_ERROR;
                }
                child->explicit_dir = 1u;
                index->archive_entry_count += 1u;
                arcx_path_free_mem((void *)heap_stack);
                return ARCX_STATUS_OK;
            }
            /* FILE + FILE conflict: classify exact / unicode_norm / case */
            int32_t subcode = ARCX_PERR_COLLISION_CASE;
            int cerr = arcx_classify_file_collision(matched_stack, path, &subcode);
            arcx_path_free_mem((void *)heap_stack);
            if (cerr != 0) {
                arcx_set_path_error_internal(
                    out_err, cerr, "collision_index",
                    "classify", "Out of memory classifying collision cause", ""
                );
                return ARCX_STATUS_ERROR;
            }
            arcx_set_path_error_internal(
                out_err, subcode, "collision_index",
                "leaf", "Archive path collision detected", path->display_utf8
            );
            return ARCX_STATUS_ERROR;
        }
    }
    arcx_path_free_mem((void *)heap_stack);

    /* New branch of `k >= 1` nodes needed starting at `attach_parent` */
    size_t k = max_d - split_idx;
    if (index->archive_entry_count >= index->limits.max_entries) {
        arcx_set_path_error_internal(
            out_err, ARCX_PERR_ENTRIES_EXCEEDED, "collision_index",
            "limits.max_entries", "Archive entry count exceeds max_entries limit", path->display_utf8
        );
        return ARCX_STATUS_ERROR;
    }
    if (k > index->max_trie_nodes || index->trie_node_count > index->max_trie_nodes - k) {
        arcx_set_path_error_internal(
            out_err, ARCX_PERR_TRIE_NODES_EXCEEDED, "collision_index",
            "max_trie_nodes", "Trie node count exceeds max_trie_nodes budget", path->display_utf8
        );
        return ARCX_STATUS_ERROR;
    }
    if (attach_parent->children.count >= index->max_children_per_dir) {
        arcx_set_path_error_internal(
            out_err, ARCX_PERR_DIR_CHILDREN_LIMIT, "collision_index",
            "max_children_per_dir", "Directory child count exceeds per-directory limit", path->display_utf8
        );
        return ARCX_STATUS_ERROR;
    }

    /* Stage rehash table (if needed) or dry-run probe check BEFORE any mutation */
    arcx_rh_slot *pending_slots = NULL;
    size_t pending_cap = 0u;
    if (arcx_rh_needs_grow(&attach_parent->children)) {
        pending_cap = (attach_parent->children.cap == 0u)
            ? ARCX_RH_INIT_CAP
            : (attach_parent->children.cap * 2u);
        if (pending_cap == 0u || pending_cap > SIZE_MAX / sizeof(*pending_slots)) {
            arcx_set_path_error_internal(
                out_err, ARCX_PERR_OOM, "collision_index",
                "rehash", "Hash table capacity overflow", ""
            );
            return ARCX_STATUS_ERROR;
        }
        pending_slots = (arcx_rh_slot *)arcx_path_calloc(pending_cap, sizeof(*pending_slots));
        if (pending_slots == NULL) {
            arcx_set_path_error_internal(
                out_err, ARCX_PERR_OOM, "collision_index",
                "rehash", "Out of memory growing directory hash table", ""
            );
            return ARCX_STATUS_ERROR;
        }
        for (size_t s = 0u; s < attach_parent->children.cap; s++) {
            arcx_rh_slot *old = &attach_parent->children.slots[s];
            if (old->node != NULL) {
                if (arcx_rh_raw_insert(pending_slots, pending_cap, old->hash, old->node) != 0) {
                    arcx_path_free_mem(pending_slots);
                    arcx_set_path_error_internal(
                        out_err, ARCX_PERR_HASH_PROBE_BUDGET, "collision_hash",
                        "rehash", "Hash probe budget exceeded during rehash", path->display_utf8
                    );
                    return ARCX_STATUS_ERROR;
                }
            }
        }
    } else {
        if (arcx_rh_dry_run_check(&attach_parent->children, attach_hash) != 0) {
            arcx_set_path_error_internal(
                out_err, ARCX_PERR_HASH_PROBE_BUDGET, "collision_hash",
                "probe", "Hash probe budget exceeded inserting directory child", path->display_utf8
            );
            return ARCX_STATUS_ERROR;
        }
    }

    /* Build detached single-chain branch in memory */
    arcx_trie_node *branch_head = NULL;
    arcx_trie_node *branch_prev = NULL;
    for (size_t j = 0u; j < k; j++) {
        size_t comp_idx = split_idx + j;
        int is_leaf = (comp_idx + 1u == max_d);
        arcx_collision_node_type ntype = (!is_leaf || path->is_dir) ? ARCX_NODE_DIR : ARCX_NODE_FILE;
        uint8_t exp_dir = (is_leaf && path->is_dir) ? 1u : 0u;

        arcx_trie_node *node = arcx_trie_node_create(
            path->comps[comp_idx].coll_key,
            path->comps[comp_idx].coll_key_len,
            path->comps[comp_idx].raw_comp,
            path->comps[comp_idx].raw_comp_len,
            ntype,
            exp_dir
        );
        if (node == NULL) {
            arcx_trie_free_subtree_iterative(branch_head);
            arcx_path_free_mem(pending_slots);
            arcx_set_path_error_internal(
                out_err, ARCX_PERR_OOM, "collision_index",
                "node", "Out of memory allocating Trie node", ""
            );
            return ARCX_STATUS_ERROR;
        }

        if (branch_prev != NULL) {
            branch_prev->children.slots = (arcx_rh_slot *)arcx_path_calloc(
                ARCX_RH_INIT_CAP, sizeof(*branch_prev->children.slots)
            );
            if (branch_prev->children.slots == NULL) {
                arcx_trie_free_subtree_iterative(node);
                arcx_trie_free_subtree_iterative(branch_head);
                arcx_path_free_mem(pending_slots);
                arcx_set_path_error_internal(
                    out_err, ARCX_PERR_OOM, "collision_index",
                    "branch_table", "Out of memory allocating branch child table", ""
                );
                return ARCX_STATUS_ERROR;
            }
            branch_prev->children.cap = ARCX_RH_INIT_CAP;
            uint64_t ch_hash = arcx_hash_component_key(index, node->key, node->key_len);
            (void)arcx_rh_raw_insert(branch_prev->children.slots, ARCX_RH_INIT_CAP, ch_hash, node);
            branch_prev->children.count = 1u;
        } else {
            branch_head = node;
        }
        branch_prev = node;
    }

    /* Pre-check attach_head insertion into pending_slots if rehash occurred (zero mutation if > 64) */
    if (pending_slots != NULL) {
        arcx_rh_table tmp_tbl;
        tmp_tbl.slots = pending_slots;
        tmp_tbl.cap = pending_cap;
        tmp_tbl.count = attach_parent->children.count;
        if (arcx_rh_dry_run_check(&tmp_tbl, attach_hash) != 0) {
            arcx_trie_free_subtree_iterative(branch_head);
            arcx_path_free_mem(pending_slots);
            arcx_set_path_error_internal(
                out_err, ARCX_PERR_HASH_PROBE_BUDGET, "collision_hash",
                "probe", "Hash probe budget exceeded inserting into rehashed table", path->display_utf8
            );
            return ARCX_STATUS_ERROR;
        }
    }

    /* ---------------- Phase 2: Infallible Single-Point Pointer Commit ---------------- */
    if (pending_slots != NULL) {
        arcx_path_free_mem(attach_parent->children.slots);
        attach_parent->children.slots = pending_slots;
        attach_parent->children.cap = pending_cap;
    }

    (void)arcx_rh_raw_insert(
        attach_parent->children.slots, attach_parent->children.cap, attach_hash, branch_head
    );
    attach_parent->children.count += 1u;
    index->archive_entry_count += 1u;
    index->trie_node_count += k;

    return ARCX_STATUS_OK;
}

arcx_result_status arcx_collision_index_insert_input(
    arcx_collision_index *index,
    const arcx_path_input *input,
    arcx_prepared_path **out_prepared,
    arcx_error **out_err
) {
    if (out_err != NULL) {
        *out_err = NULL;
    }
    if (out_prepared != NULL) {
        *out_prepared = NULL;
    }
    if (index == NULL) {
        arcx_set_path_error_internal(
            out_err, ARCX_PERR_INVALID_ARG, "collision_index",
            "index", "NULL collision index pointer", ""
        );
        return ARCX_STATUS_ERROR;
    }
    arcx_prepared_path *pp = NULL;
    arcx_result_status st = arcx_prepared_path_create(
        input, index->profile, &index->limits, &pp, out_err
    );
    if (st != ARCX_STATUS_OK) {
        return st;
    }
    st = arcx_collision_index_insert(index, pp, out_err);
    if (st != ARCX_STATUS_OK) {
        arcx_prepared_path_destroy(pp);
        return st;
    }
    if (out_prepared != NULL) {
        *out_prepared = pp;
    } else {
        arcx_prepared_path_destroy(pp);
    }
    return ARCX_STATUS_OK;
}

int arcx_collision_index_lookup(
    const arcx_collision_index *index,
    const arcx_prepared_path *path,
    arcx_collision_node_type *out_type,
    uint8_t *out_explicit_dir
) {
    if (index == NULL || index->root == NULL || path == NULL || path->comp_count == 0u) {
        return 0;
    }
    const arcx_trie_node *cur = index->root;
    for (size_t i = 0u; i < path->comp_count; i++) {
        uint64_t h = arcx_hash_component_key(
            index, path->comps[i].coll_key, path->comps[i].coll_key_len
        );
        const arcx_trie_node *child = arcx_rh_lookup(
            &cur->children, h, path->comps[i].coll_key, path->comps[i].coll_key_len
        );
        if (child == NULL) {
            return 0;
        }
        cur = child;
    }
    if (out_type != NULL) {
        *out_type = cur->node_type;
    }
    if (out_explicit_dir != NULL) {
        *out_explicit_dir = cur->explicit_dir;
    }
    return 1;
}

arcx_collision_stats arcx_collision_index_get_stats(const arcx_collision_index *index) {
    arcx_collision_stats stats;
    memset(&stats, 0, sizeof(stats));
    if (index != NULL) {
        stats.archive_entry_count = index->archive_entry_count;
        stats.trie_node_count = index->trie_node_count;
        if (index->root != NULL) {
            stats.root_child_count = index->root->children.count;
        }
    }
    return stats;
}

void arcx_collision_index_destroy(arcx_collision_index *index) {
    if (index == NULL) {
        return;
    }
    arcx_trie_free_subtree_iterative(index->root);
    index->root = NULL;
    index->archive_entry_count = 0u;
    index->trie_node_count = 0u;
    arcx_path_free_mem(index);
}
