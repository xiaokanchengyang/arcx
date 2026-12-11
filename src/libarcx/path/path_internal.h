#ifndef ARCX_PATH_INTERNAL_H
#define ARCX_PATH_INTERNAL_H

/*
 * Internal P1-02B Path Engine & Collision Index Declarations.
 * Never exposed in include/arcx/ or shared-library export tables.
 */

#include "arcx/error.h"
#include "arcx/types.h"

#include <stddef.h>
#include <stdint.h>

/* Internal runtime error subcodes (>= 1500, mapped cleanly to ARCX_ERR_INTERNAL = 70) */
enum {
    ARCX_PERR_OOM = 1501,
    ARCX_PERR_RNG_FAILED = 1502
};

/* Axis A: Path syntax and encoding legality rules */
typedef enum arcx_path_syntax_policy {
    ARCX_SYNTAX_POSIX_BYTES = 1,
    ARCX_SYNTAX_POSIX_UTF8 = 2,
    ARCX_SYNTAX_WIN32_STRICT = 3
} arcx_path_syntax_policy;

/* Axis B: Per-component collision key folding rules */
typedef enum arcx_path_collision_policy {
    ARCX_COLL_RAW_BYTES = 1,
    ARCX_COLL_WIN32_1TO1_LOWER = 2,
    ARCX_COLL_UNICODE_NFD_CFOLD = 3
} arcx_path_collision_policy;

typedef struct arcx_path_component {
    const uint8_t *raw_comp;
    size_t raw_comp_len;
    char *coll_key;
    size_t coll_key_len;
} arcx_path_component;

typedef struct arcx_prepared_path {
    uint8_t *raw_bytes;
    size_t raw_len;
    arcx_path_encoding encoding;
    arcx_path_source_encoding source_encoding;
    char *display_utf8;
    arcx_path_policy profile;
    arcx_path_syntax_policy syntax_policy;
    arcx_path_collision_policy collision_policy;
    uint8_t is_dir;
    size_t comp_count;
    arcx_path_component *comps;
} arcx_prepared_path;

/* Optional internal white-box allocator hooks for OOM fault injection tests */
typedef struct arcx_path_alloc_hooks {
    void *(*alloc_fn)(size_t size, void *user_data);
    void (*free_fn)(void *ptr, void *user_data);
    void *user_data;
} arcx_path_alloc_hooks;

void arcx_path_set_alloc_hooks_for_test(const arcx_path_alloc_hooks *hooks);
void *arcx_path_malloc(size_t size);
void *arcx_path_calloc(size_t count, size_t elem_size);
void arcx_path_free_mem(void *ptr);

/* Dual-axis mapping helpers */
int arcx_path_resolve_policies(
    arcx_path_policy profile,
    arcx_path_syntax_policy *out_syntax,
    arcx_path_collision_policy *out_coll
);

/* Strict RFC-3629 UTF-8 validator (1 = valid UTF-8, 0 = invalid bytes) */
int arcx_path_validate_utf8_rfc3629(const uint8_t *bytes, size_t len);

/* Initialize a clean caller input descriptor with struct_size & version */
void arcx_path_input_init(
    arcx_path_input *input,
    const uint8_t *raw_bytes,
    size_t raw_len,
    uint8_t is_dir
);

/* Safely ignore any untrusted external view fields and return canonical input */
arcx_path_input arcx_path_input_from_untrusted_view(
    const arcx_path_view *untrusted_view,
    uint8_t is_dir
);

/* Build safe display UTF-8 (\xHH escapes for C0/DEL/C1/non-UTF8 bytes). */
char *arcx_path_build_display_utf8(
    const uint8_t *raw_bytes,
    size_t raw_len,
    arcx_path_encoding enc
);

/*
 * Prepare and validate path using the early private snapshot pipeline.
 * - Initializes `*out_path = NULL` and `*out_err = NULL` on entry.
 * - Uses default safe limits if `limits == NULL`.
 * - Returns ARCX_STATUS_OK on success (caller owns `*out_path`, destroys via
 *   `arcx_prepared_path_destroy()`).
 * - On OOM: cleans up all partial state cleanly and never leaks.
 */
arcx_result_status arcx_prepared_path_create(
    const arcx_path_input *input,
    arcx_path_policy profile,
    const arcx_resource_limits *limits,
    arcx_prepared_path **out_path,
    arcx_error **out_err
);

/* Borrowed view valid ONLY while `path` remains alive and un-destroyed. */
arcx_path_view arcx_prepared_path_as_view(const arcx_prepared_path *path);

void arcx_prepared_path_destroy(arcx_prepared_path *path);

/* Internal category lookup matching ARCX_PERR_* stable subcodes */
arcx_error_category arcx_path_error_category_for_subcode(int32_t code);

/* Exposed internally for collision engine & unit white-box tests */
void arcx_set_path_error_internal(
    arcx_error **out_err,
    int32_t subcode,
    const char *stage,
    const char *source,
    const char *message,
    const char *detail
);

/* --- Collision Engine (SipHash-2-4 + Robin Hood Transactional Directory Trie) --- */

#define ARCX_TRIE_MAX_PROBE_STEPS      64u
#define ARCX_TRIE_DEFAULT_MAX_NODES    ((size_t)4000000u)
#define ARCX_TRIE_DEFAULT_MAX_CHILDREN ((size_t)262144u)

typedef struct arcx_collision_index arcx_collision_index;

typedef enum arcx_collision_node_type {
    ARCX_NODE_DIR = 1,
    ARCX_NODE_FILE = 2
} arcx_collision_node_type;

typedef struct arcx_collision_options {
    uint32_t struct_size;
    uint32_t version;
    arcx_path_policy profile;
    const arcx_resource_limits *limits;
    size_t max_trie_nodes;        /* 0 -> ARCX_TRIE_DEFAULT_MAX_NODES */
    size_t max_children_per_dir;  /* 0 -> min(max_entries, ARCX_TRIE_DEFAULT_MAX_CHILDREN) */
} arcx_collision_options;

typedef struct arcx_collision_stats {
    uint64_t archive_entry_count; /* Actual submitted archive entries (<= max_entries) */
    size_t trie_node_count;       /* Actual allocated Trie nodes excl. root (<= max_trie_nodes) */
    size_t root_child_count;      /* Direct children under root */
} arcx_collision_stats;

typedef uint64_t (*arcx_collision_hash_fn)(
    const uint8_t key[16],
    const void *data,
    size_t len
);

/* Official SipHash-2-4 (exposed internally for NIST/official reference vector testing) */
uint64_t arcx_siphash24(const uint8_t key[16], const void *data, size_t len);

/* Internal test hook to deterministically simulate hash flooding / digest collisions */
void arcx_collision_set_hash_hook_for_test(arcx_collision_hash_fn fn);

void arcx_collision_options_init(
    arcx_collision_options *opts,
    arcx_path_policy profile,
    const arcx_resource_limits *limits
);

/* Creates transactional collision index seeded by 128-bit OS CSPRNG (Fail-Closed on RNG failure). */
arcx_result_status arcx_collision_index_create(
    const arcx_collision_options *opts,
    arcx_collision_index **out_index,
    arcx_error **out_err
);

/* Transactional 2-phase insert: zero mutation of existing Trie or counters on ANY failure/OOM. */
arcx_result_status arcx_collision_index_insert(
    arcx_collision_index *index,
    const arcx_prepared_path *path,
    arcx_error **out_err
);

/* Convenience helper: prepare path (with early snapshot) and insert transactionally. */
arcx_result_status arcx_collision_index_insert_input(
    arcx_collision_index *index,
    const arcx_path_input *input,
    arcx_prepared_path **out_prepared,
    arcx_error **out_err
);

/* Read-only lookup by prepared path components; returns 1 if all components exist, 0 otherwise. */
int arcx_collision_index_lookup(
    const arcx_collision_index *index,
    const arcx_prepared_path *path,
    arcx_collision_node_type *out_type,
    uint8_t *out_explicit_dir
);

arcx_collision_stats arcx_collision_index_get_stats(const arcx_collision_index *index);

/* Non-recursive iterative O(1)-auxiliary-memory teardown (safe for arbitrary tree depth & OOM). */
void arcx_collision_index_destroy(arcx_collision_index *index);

#endif /* ARCX_PATH_INTERNAL_H */
