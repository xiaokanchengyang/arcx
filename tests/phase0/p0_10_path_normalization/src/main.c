#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <utf8proc.h>

/*
 * P0-10: Cross-Platform Path Normalization, Raw/Display/Key Separation & Collision Matrix
 *
 * Strictly separates:
 *   1. raw_bytes / raw_len  : immutable archive identity (never normalized/rewritten)
 *   2. display_utf8         : safe NUL-terminated UTF-8 string for UI/logs
 *   3. collision_key        : policy-specific in-memory comparison key
 */

typedef enum arcx_fs_policy {
    ARCX_FS_POSIX_STRICT_BYTES = 0,
    ARCX_FS_NTFS_WIN32 = 1,
    ARCX_FS_MACOS_APFS = 2,
    ARCX_FS_CROSS_PLATFORM_STRICT = 3
} arcx_fs_policy_t;

typedef enum arcx_path_err {
    PATH_OK = 0,
    PATH_ERR_INVALID = -1,
    PATH_ERR_TRAVERSAL = -2,
    PATH_ERR_SEPARATOR = -3,
    PATH_ERR_INVALID_UTF8 = -4,
    PATH_ERR_WIN_RESERVED = -5,
    PATH_ERR_WIN_ILLEGAL_CHAR = -6,
    PATH_ERR_TRAILING_SPACE_DOT = -7,
    PATH_ERR_COLLISION_EXACT = -8,
    PATH_ERR_COLLISION_CASE = -9,
    PATH_ERR_COLLISION_UNICODE_NORM = -10,
    PATH_ERR_COLLISION_FILE_DIR = -11
} arcx_path_err_t;

typedef enum arcx_path_enc {
    ENC_ASCII = 0,
    ENC_UTF8 = 1,
    ENC_RAW_NON_UTF8 = 2
} arcx_path_enc_t;

static const char *policy_str(arcx_fs_policy_t p) {
    switch (p) {
        case ARCX_FS_POSIX_STRICT_BYTES: return "POSIX_BYTES";
        case ARCX_FS_NTFS_WIN32: return "NTFS_WIN32";
        case ARCX_FS_MACOS_APFS: return "MACOS_APFS";
        case ARCX_FS_CROSS_PLATFORM_STRICT: return "CROSS_STRICT";
        default: return "UNKNOWN";
    }
}

static const char *perr_str(arcx_path_err_t e) {
    switch (e) {
        case PATH_OK: return "OK";
        case PATH_ERR_INVALID: return "ERR_INVALID_PATH";
        case PATH_ERR_TRAVERSAL: return "ERR_TRAVERSAL";
        case PATH_ERR_SEPARATOR: return "ERR_BACKSLASH_SEP";
        case PATH_ERR_INVALID_UTF8: return "ERR_INVALID_UTF8";
        case PATH_ERR_WIN_RESERVED: return "ERR_WIN_RESERVED";
        case PATH_ERR_WIN_ILLEGAL_CHAR: return "ERR_WIN_ILLEGAL_CHAR";
        case PATH_ERR_TRAILING_SPACE_DOT: return "ERR_TRAILING_SPACE_DOT";
        case PATH_ERR_COLLISION_EXACT: return "ERR_COLLISION_EXACT";
        case PATH_ERR_COLLISION_CASE: return "ERR_COLLISION_CASE";
        case PATH_ERR_COLLISION_UNICODE_NORM: return "ERR_COLLISION_UNICODE_NORM";
        case PATH_ERR_COLLISION_FILE_DIR: return "ERR_COLLISION_FILE_DIR";
        default: return "ERR_UNKNOWN";
    }
}

static int validate_utf8_strict(const uint8_t *s, size_t len, int *out_ascii) {
    int ascii = 1;
    size_t i = 0;
    while (i < len) {
        uint8_t b0 = s[i];
        if (b0 <= 0x7Fu) {
            i += 1;
            continue;
        }
        ascii = 0;
        if ((b0 & 0xE0u) == 0xC0u) {
            if (i + 1 >= len || b0 < 0xC2u || (s[i + 1] & 0xC0u) != 0x80u) return 0;
            i += 2;
        } else if ((b0 & 0xF0u) == 0xE0u) {
            if (i + 2 >= len) return 0;
            uint8_t b1 = s[i + 1], b2 = s[i + 2];
            if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u) return 0;
            if (b0 == 0xE0u && b1 < 0xA0u) return 0;
            if (b0 == 0xEDu && b1 >= 0xA0u) return 0;
            i += 3;
        } else if ((b0 & 0xF8u) == 0xF0u) {
            if (i + 3 >= len) return 0;
            uint8_t b1 = s[i + 1], b2 = s[i + 2], b3 = s[i + 3];
            if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u || (b3 & 0xC0u) != 0x80u) return 0;
            if (b0 == 0xF0u && b1 < 0x90u) return 0;
            if (b0 > 0xF4u || (b0 == 0xF4u && b1 > 0x8Fu)) return 0;
            i += 4;
        } else {
            return 0;
        }
    }
    if (out_ascii) *out_ascii = ascii;
    return 1;
}

static char *build_safe_display_utf8(const uint8_t *raw, size_t len, arcx_path_enc_t enc) {
    /* Reserve generous space for \xHH escapes if non-UTF8 or control chars appear */
    size_t cap = len * 4u + 1u;
    char *out = malloc(cap);
    if (!out) return NULL;
    size_t pos = 0;
    if (enc != ENC_RAW_NON_UTF8) {
        for (size_t i = 0; i < len; i++) {
            uint8_t c = raw[i];
            if (c < 0x20u || c == 0x7Fu) {
                pos += (size_t)snprintf(out + pos, cap - pos, "\\x%02X", c);
            } else {
                out[pos++] = (char)c;
            }
        }
    } else {
        for (size_t i = 0; i < len; i++) {
            uint8_t c = raw[i];
            if (c >= 0x20u && c <= 0x7Eu) {
                out[pos++] = (char)c;
            } else {
                pos += (size_t)snprintf(out + pos, cap - pos, "\\x%02X", c);
            }
        }
    }
    out[pos] = '\0';
    return out;
}

static int is_win_reserved_stem(const char *comp, size_t len) {
    /* Strip after first '.' (e.g., CON.txt, lpt1.tar.gz -> stem before dot) */
    size_t stem_len = len;
    for (size_t i = 0; i < len; i++) {
        if (comp[i] == '.') {
            stem_len = i;
            break;
        }
    }
    if (stem_len < 3 || stem_len > 4) return 0;
    char upper[5] = {0};
    for (size_t i = 0; i < stem_len; i++) {
        upper[i] = (char)toupper((unsigned char)comp[i]);
    }
    if (strcmp(upper, "CON") == 0 || strcmp(upper, "PRN") == 0 ||
        strcmp(upper, "AUX") == 0 || strcmp(upper, "NUL") == 0) {
        return 1;
    }
    if ((strncmp(upper, "COM", 3) == 0 || strncmp(upper, "LPT", 3) == 0) &&
        stem_len == 4 && upper[3] >= '1' && upper[3] <= '9') {
        return 1;
    }
    return 0;
}

static int has_win_illegal_char(const char *comp, size_t len) {
    for (size_t i = 0; i < len; i++) {
        uint8_t c = (uint8_t)comp[i];
        if (c < 0x20u) return 1;
        switch (c) {
            case '<': case '>': case ':': case '"':
            case '/': case '\\': case '|': case '?': case '*':
                return 1;
            default: break;
        }
    }
    return 0;
}

/* Compute policy-specific collision key for one validated path component */
static arcx_path_err_t compute_comp_key(const char *comp, size_t len,
                                        arcx_fs_policy_t pol,
                                        char **out_key, size_t *out_len) {
    if (pol == ARCX_FS_POSIX_STRICT_BYTES) {
        char *k = malloc(len + 1u);
        if (!k) return PATH_ERR_INVALID;
        memcpy(k, comp, len);
        k[len] = '\0';
        *out_key = k;
        *out_len = len;
        return PATH_OK;
    }

    if (pol == ARCX_FS_NTFS_WIN32) {
        /* NTFS: simple 1:1 Unicode lowercase without NFC/NFD composition folding */
        size_t cap = len * 4u + 1u;
        uint8_t *buf = malloc(cap);
        if (!buf) return PATH_ERR_INVALID;
        size_t bpos = 0;
        const uint8_t *p = (const uint8_t *)comp;
        utf8proc_ssize_t rem = (utf8proc_ssize_t)len;
        while (rem > 0) {
            utf8proc_int32_t cp = 0;
            utf8proc_ssize_t adv = utf8proc_iterate(p, rem, &cp);
            if (adv <= 0 || cp < 0) {
                free(buf);
                return PATH_ERR_INVALID_UTF8;
            }
            utf8proc_int32_t lc = utf8proc_tolower(cp);
            utf8proc_ssize_t enc_len = utf8proc_encode_char(lc, buf + bpos);
            if (enc_len <= 0) {
                free(buf);
                return PATH_ERR_INVALID_UTF8;
            }
            bpos += (size_t)enc_len;
            p += adv;
            rem -= adv;
        }
        buf[bpos] = '\0';
        *out_key = (char *)buf;
        *out_len = bpos;
        return PATH_OK;
    }

    /* ARCX_FS_MACOS_APFS and ARCX_FS_CROSS_PLATFORM_STRICT:
     * Unicode Case Folding + NFD Canonical Decomposition (catches NFC vs NFD and case) */
    utf8proc_uint8_t *mapped = NULL;
    const unsigned int fold_opts = (
        (unsigned int)UTF8PROC_STABLE |
        (unsigned int)UTF8PROC_DECOMPOSE |
        (unsigned int)UTF8PROC_CASEFOLD
    );
    utf8proc_ssize_t mlen = utf8proc_map(
        (const utf8proc_uint8_t *)comp,
        (utf8proc_ssize_t)len,
        &mapped,
        fold_opts
    );
    if (mlen < 0 || !mapped) {
        if (mapped) utf8proc_free(mapped);
        return PATH_ERR_INVALID_UTF8;
    }
    /* Copy into standard malloc buffer so callers free uniformly with free() */
    char *k = malloc((size_t)mlen + 1u);
    if (!k) {
        utf8proc_free(mapped);
        return PATH_ERR_INVALID;
    }
    memcpy(k, mapped, (size_t)mlen);
    k[mlen] = '\0';
    utf8proc_free(mapped);
    *out_key = k;
    *out_len = (size_t)mlen;
    return PATH_OK;
}

typedef struct arcx_prepared_path {
    uint8_t *raw_bytes;
    size_t raw_len;
    arcx_path_enc_t enc;
    char *display_utf8;
    int is_dir;
    size_t comp_count;
    char **keys;        /* Per-component collision key */
    size_t *key_lens;
    char **raw_comps;   /* Exact raw component bytes (for NFC/NFD vs case root cause classification) */
    size_t *raw_comp_lens;
} arcx_prepared_path_t;

static void prepared_path_free(arcx_prepared_path_t *pp) {
    if (!pp) return;
    free(pp->raw_bytes);
    free(pp->display_utf8);
    for (size_t i = 0; i < pp->comp_count; i++) {
        free(pp->keys[i]);
        free(pp->raw_comps[i]);
    }
    free((void *)pp->keys);
    free(pp->key_lens);
    free((void *)pp->raw_comps);
    free(pp->raw_comp_lens);
    memset(pp, 0, sizeof(*pp));
}

static arcx_path_err_t prepare_path(const char *raw, size_t raw_len, int is_dir,
                                    arcx_fs_policy_t pol, arcx_prepared_path_t *out) {
    memset(out, 0, sizeof(*out));
    if (!raw || raw_len == 0) return PATH_ERR_INVALID;
    if (memchr(raw, '\0', raw_len) != NULL) return PATH_ERR_INVALID;
    if (raw[0] == '/') return PATH_ERR_TRAVERSAL;
    if (raw_len >= 2 && isalpha((unsigned char)raw[0]) && raw[1] == ':') return PATH_ERR_TRAVERSAL;

    /* Backslash check */
    if (memchr(raw, '\\', raw_len) != NULL) return PATH_ERR_SEPARATOR;

    int ascii = 0;
    int u8_ok = validate_utf8_strict((const uint8_t *)raw, raw_len, &ascii);
    arcx_path_enc_t enc = u8_ok ? (ascii ? ENC_ASCII : ENC_UTF8) : ENC_RAW_NON_UTF8;

    out->raw_bytes = malloc(raw_len + 1u);
    if (!out->raw_bytes) return PATH_ERR_INVALID;
    memcpy(out->raw_bytes, raw, raw_len);
    out->raw_bytes[raw_len] = '\0';
    out->raw_len = raw_len;
    out->enc = enc;
    out->is_dir = is_dir;
    out->display_utf8 = build_safe_display_utf8(out->raw_bytes, raw_len, enc);

    /* Windows / Cross-platform / APFS UTF-8 requirements */
    if (pol != ARCX_FS_POSIX_STRICT_BYTES && enc == ENC_RAW_NON_UTF8) {
        prepared_path_free(out);
        return PATH_ERR_INVALID_UTF8;
    }

    /* Count & parse components */
    size_t cap = 8u;
    out->keys = (char **)calloc(cap, sizeof(char *));
    out->key_lens = calloc(cap, sizeof(size_t));
    out->raw_comps = (char **)calloc(cap, sizeof(char *));
    out->raw_comp_lens = calloc(cap, sizeof(size_t));
    if (!out->keys || !out->key_lens || !out->raw_comps || !out->raw_comp_lens) {
        prepared_path_free(out);
        return PATH_ERR_INVALID;
    }

    size_t i = 0;
    while (i < raw_len) {
        while (i < raw_len && raw[i] == '/') i++;
        if (i >= raw_len) break;
        size_t start = i;
        while (i < raw_len && raw[i] != '/') i++;
        size_t clen = i - start;
        const char *cp = raw + start;

        if (clen == 1 && cp[0] == '.') {
            prepared_path_free(out);
            return PATH_ERR_INVALID;
        }
        if (clen == 2 && cp[0] == '.' && cp[1] == '.') {
            prepared_path_free(out);
            return PATH_ERR_TRAVERSAL;
        }

        if (pol == ARCX_FS_NTFS_WIN32 || pol == ARCX_FS_CROSS_PLATFORM_STRICT) {
            if (cp[clen - 1] == ' ' || cp[clen - 1] == '.') {
                prepared_path_free(out);
                return PATH_ERR_TRAILING_SPACE_DOT;
            }
            if (has_win_illegal_char(cp, clen)) {
                prepared_path_free(out);
                return PATH_ERR_WIN_ILLEGAL_CHAR;
            }
            if (is_win_reserved_stem(cp, clen)) {
                prepared_path_free(out);
                return PATH_ERR_WIN_RESERVED;
            }
        }

        if (out->comp_count == cap) {
            size_t new_cap = cap * 2u;
            char **tmp_keys = (char **)realloc((void *)out->keys, new_cap * sizeof(char *));
            if (!tmp_keys) { prepared_path_free(out); return PATH_ERR_INVALID; }
            out->keys = tmp_keys;

            size_t *tmp_klens = realloc(out->key_lens, new_cap * sizeof(size_t));
            if (!tmp_klens) { prepared_path_free(out); return PATH_ERR_INVALID; }
            out->key_lens = tmp_klens;

            char **tmp_rcomps = (char **)realloc((void *)out->raw_comps, new_cap * sizeof(char *));
            if (!tmp_rcomps) { prepared_path_free(out); return PATH_ERR_INVALID; }
            out->raw_comps = tmp_rcomps;

            size_t *tmp_rclens = realloc(out->raw_comp_lens, new_cap * sizeof(size_t));
            if (!tmp_rclens) { prepared_path_free(out); return PATH_ERR_INVALID; }
            out->raw_comp_lens = tmp_rclens;

            cap = new_cap;
        }

        char *key = NULL;
        size_t klen = 0;
        arcx_path_err_t ke = compute_comp_key(cp, clen, pol, &key, &klen);
        if (ke != PATH_OK) {
            prepared_path_free(out);
            return ke;
        }
        char *rc = malloc(clen + 1u);
        memcpy(rc, cp, clen);
        rc[clen] = '\0';

        out->keys[out->comp_count] = key;
        out->key_lens[out->comp_count] = klen;
        out->raw_comps[out->comp_count] = rc;
        out->raw_comp_lens[out->comp_count] = clen;
        out->comp_count++;
    }

    if (out->comp_count == 0) {
        prepared_path_free(out);
        return PATH_ERR_INVALID;
    }
    return PATH_OK;
}

/* Pre-extraction in-memory directory tree collision index */
typedef struct index_entry {
    arcx_prepared_path_t path;
} index_entry_t;

typedef struct collision_index {
    index_entry_t *entries;
    size_t count;
    size_t cap;
    arcx_fs_policy_t pol;
} collision_index_t;

static void index_init(collision_index_t *idx, arcx_fs_policy_t pol) {
    idx->entries = NULL;
    idx->count = 0;
    idx->cap = 0;
    idx->pol = pol;
}

static void index_free(collision_index_t *idx) {
    for (size_t i = 0; i < idx->count; i++) {
        prepared_path_free(&idx->entries[i].path);
    }
    free(idx->entries);
    idx->entries = NULL;
    idx->count = 0;
    idx->cap = 0;
}

static int keys_equal(const arcx_prepared_path_t *a, const arcx_prepared_path_t *b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (a->key_lens[i] != b->key_lens[i]) return 0;
        if (memcmp(a->keys[i], b->keys[i], a->key_lens[i]) != 0) return 0;
    }
    return 1;
}

static int raws_equal(const arcx_prepared_path_t *a, const arcx_prepared_path_t *b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (a->raw_comp_lens[i] != b->raw_comp_lens[i]) return 0;
        if (memcmp(a->raw_comps[i], b->raw_comps[i], a->raw_comp_lens[i]) != 0) return 0;
    }
    return 1;
}

static arcx_path_err_t classify_diff_cause(const arcx_prepared_path_t *a,
                                           const arcx_prepared_path_t *b,
                                           size_t n) {
    if (raws_equal(a, b, n)) return PATH_ERR_COLLISION_EXACT;
    /* Check if differing component only differs in ASCII/Unicode case vs Unicode NFD/NFC form */
    const unsigned int decomp_opts = (
        (unsigned int)UTF8PROC_STABLE | (unsigned int)UTF8PROC_DECOMPOSE
    );
    for (size_t i = 0; i < n; i++) {
        utf8proc_uint8_t *na = NULL, *nb = NULL;
        utf8proc_ssize_t la = utf8proc_map((const utf8proc_uint8_t *)a->raw_comps[i],
                                           (utf8proc_ssize_t)a->raw_comp_lens[i],
                                           &na, decomp_opts);
        utf8proc_ssize_t lb = utf8proc_map((const utf8proc_uint8_t *)b->raw_comps[i],
                                           (utf8proc_ssize_t)b->raw_comp_lens[i],
                                           &nb, decomp_opts);
        int eq_nfd_no_case = (la >= 0 && lb >= 0 && la == lb && memcmp(na, nb, (size_t)la) == 0);
        if (na) utf8proc_free(na);
        if (nb) utf8proc_free(nb);
        if (eq_nfd_no_case &&
            (a->raw_comp_lens[i] != b->raw_comp_lens[i] ||
             memcmp(a->raw_comps[i], b->raw_comps[i], a->raw_comp_lens[i]) != 0)) {
            return PATH_ERR_COLLISION_UNICODE_NORM;
        }
    }
    return PATH_ERR_COLLISION_CASE;
}

static arcx_path_err_t index_insert(collision_index_t *idx, const char *raw, size_t raw_len,
                                    int is_dir, char *out_raw_check, size_t check_cap) {
    arcx_prepared_path_t cand;
    arcx_path_err_t err = prepare_path(raw, raw_len, is_dir, idx->pol, &cand);
    if (out_raw_check && check_cap > 0) snprintf(out_raw_check, check_cap, "rejected");
    if (err != PATH_OK) return err;

    /* Verify raw_bytes stayed 100% identical to input */
    if (out_raw_check && check_cap > 0) {
        int intact = (cand.raw_len == raw_len && memcmp(cand.raw_bytes, raw, raw_len) == 0);
        snprintf(out_raw_check, check_cap, "%s", intact ? "INTACT" : "MUTATED");
    }

    for (size_t i = 0; i < idx->count; i++) {
        const arcx_prepared_path_t *ex = &idx->entries[i].path;
        size_t min_n = (ex->comp_count < cand.comp_count) ? ex->comp_count : cand.comp_count;
        if (!keys_equal(ex, &cand, min_n)) continue;

        if (ex->comp_count == cand.comp_count) {
            if (ex->is_dir && cand.is_dir) {
                /* Merging same existing directory component is allowed only if not colliding types */
                prepared_path_free(&cand);
                return PATH_OK;
            }
            if (ex->is_dir != cand.is_dir) {
                prepared_path_free(&cand);
                return PATH_ERR_COLLISION_FILE_DIR;
            }
            arcx_path_err_t cause = classify_diff_cause(ex, &cand, min_n);
            prepared_path_free(&cand);
            return cause;
        }
        /* Prefix match where shorter path is a FILE! */
        if ((ex->comp_count < cand.comp_count && !ex->is_dir) ||
            (cand.comp_count < ex->comp_count && !cand.is_dir)) {
            prepared_path_free(&cand);
            return PATH_ERR_COLLISION_FILE_DIR;
        }
    }

    if (idx->count == idx->cap) {
        size_t new_cap = (idx->cap == 0) ? 16u : idx->cap * 2u;
        index_entry_t *tmp_entries = realloc(idx->entries, new_cap * sizeof(index_entry_t));
        if (!tmp_entries) {
            prepared_path_free(&cand);
            return PATH_ERR_INVALID;
        }
        idx->entries = tmp_entries;
        idx->cap = new_cap;
    }
    idx->entries[idx->count++].path = cand;
    return PATH_OK;
}

typedef struct path_pair_case {
    const char *label;
    const char *first;
    size_t first_len;
    const char *second; /* optional second colliding/adjacent path */
    size_t second_len;
    int first_is_dir;
    int second_is_dir;
} path_pair_case_t;

int main(void) {
    printf("=== P0-10: Cross-Platform Path Normalization & Collision Matrix (Simulated Policies) ===\n");
    printf("Unicode library: utf8proc version=%s (Unicode %s)\n\n",
           utf8proc_version(), utf8proc_unicode_version());

    const path_pair_case_t cases[] = {
        {"01_nfc_vs_nfd_cafe",        "dir/caf\xC3\xA9" ".txt",     13, "dir/cafe\xCC\x81" ".txt",   14, 0, 0},
        {"02_ascii_case",             "Readme.md",                   9, "README.MD",                   9, 0, 0},
        {"03_unicode_case_eacute",    "caf\xC3\x89" ".txt",          9, "caf\xC3\xA9" ".txt",          9, 0, 0},
        {"04_unicode_case_greek",     "\xCE\xA9" ".txt",             6, "\xCF\x89" ".txt",             6, 0, 0},
        {"05_german_sharp_s",         "stra\xC3\x9F" "e.txt",       11, "STRASSE.txt",                11, 0, 0},
        {"06_nfc_plus_case",          "CAF\xC3\x89" ".txt",          9, "cafe\xCC\x81" ".txt",        10, 0, 0},
        {"07_duplicate_exact",        "sub/file.bin",               12, "sub/file.bin",               12, 0, 0},
        {"08_file_then_subfile",      "pkg/item",                    8, "pkg/item/sub.txt",           16, 0, 0},
        {"09_dir_then_samefile",      "pkg/obj",                     7, "pkg/OBJ",                     7, 1, 0},
        {"10_backslash_sep",          "sub\\evil.txt",              12, NULL,                          0, 0, 0},
        {"11_win_reserved_con",       "CON",                         3, NULL,                          0, 0, 0},
        {"12_win_reserved_nul_ext",   "sub/nul.tar.gz",             14, NULL,                          0, 0, 0},
        {"13_win_illegal_colon",      "sub/a:b.txt",                11, NULL,                          0, 0, 0},
        {"14_trailing_space",         "sub/name ",                   9, NULL,                          0, 0, 0},
        {"15_trailing_dot",           "sub/name.",                   9, NULL,                          0, 0, 0},
        {"16_raw_non_utf8_posix",     "bin/\xFF\xFE" ".dat",        10, "bin/\xFF\xFE" ".dat",        10, 0, 0},
        {"17_valid_emoji_zh",         "dir/\xE4\xB8\xAD\xE6\x96\x87_\xF0\x9F\x9A\x80" ".txt", 19, NULL, 0, 0, 0},
        {"18_dup_slash_collapse",     "sub//file.bin",              13, "sub/file.bin",               12, 0, 0},
        {"19_trailing_space_dot_mix", "sub/evil . ",                11, NULL,                          0, 0, 0},
        {"20_case_file_vs_subdir",    "pkg/sub",                     7, "PKG/SUB/leaf.txt",           16, 0, 0},
    };

    const arcx_fs_policy_t pols[4] = {
        ARCX_FS_POSIX_STRICT_BYTES,
        ARCX_FS_NTFS_WIN32,
        ARCX_FS_MACOS_APFS,
        ARCX_FS_CROSS_PLATFORM_STRICT
    };

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        const path_pair_case_t *tc = &cases[i];
        printf("[%s]\n", tc->label);
        for (size_t pi = 0; pi < 4; pi++) {
            collision_index_t idx;
            index_init(&idx, pols[pi]);
            char raw1_chk[16] = "-";
            char raw2_chk[16] = "-";
            arcx_path_err_t r1 = index_insert(&idx, tc->first, tc->first_len, tc->first_is_dir,
                                              raw1_chk, sizeof(raw1_chk));
            arcx_path_err_t r2 = PATH_OK;
            if (tc->second != NULL) {
                r2 = index_insert(&idx, tc->second, tc->second_len, tc->second_is_dir,
                                  raw2_chk, sizeof(raw2_chk));
            }
            printf("  %-13s | e1=%-24s(raw=%-8s) | e2=%s\n",
                   policy_str(pols[pi]),
                   perr_str(r1), raw1_chk,
                   tc->second ? perr_str(r2) : "N/A");
            index_free(&idx);
        }
    }

    return 0;
}
