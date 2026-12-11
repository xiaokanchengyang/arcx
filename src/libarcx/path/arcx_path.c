#include "path/path_internal.h"
#include "core/error_internal.h"

#include <utf8proc.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ARCX_PATH_DEFAULT_MAX_LENGTH UINT32_C(4096)
#define ARCX_PATH_DEFAULT_MAX_DEPTH  UINT32_C(128)

static arcx_path_alloc_hooks g_path_alloc_hooks = { NULL, NULL, NULL };

void arcx_path_set_alloc_hooks_for_test(const arcx_path_alloc_hooks *hooks) {
    if (hooks == NULL) {
        g_path_alloc_hooks.alloc_fn = NULL;
        g_path_alloc_hooks.free_fn = NULL;
        g_path_alloc_hooks.user_data = NULL;
    } else {
        g_path_alloc_hooks = *hooks;
    }
}

void *arcx_path_malloc(size_t size) {
    size_t req = (size > 0u) ? size : 1u;
    if (g_path_alloc_hooks.alloc_fn != NULL) {
        return g_path_alloc_hooks.alloc_fn(req, g_path_alloc_hooks.user_data);
    }
    return malloc(req);
}

void *arcx_path_calloc(size_t count, size_t elem_size) {
    if (count > 0u && elem_size > SIZE_MAX / count) {
        return NULL;
    }
    size_t total = count * elem_size;
    void *ptr = arcx_path_malloc((total > 0u) ? total : 1u);
    if (ptr != NULL && total > 0u) {
        memset(ptr, 0, total);
    }
    return ptr;
}

void arcx_path_free_mem(void *ptr) {
    if (ptr == NULL) {
        return;
    }
    if (g_path_alloc_hooks.free_fn != NULL) {
        g_path_alloc_hooks.free_fn(ptr, g_path_alloc_hooks.user_data);
    } else {
        free(ptr);
    }
}

int arcx_path_resolve_policies(
    arcx_path_policy profile,
    arcx_path_syntax_policy *out_syntax,
    arcx_path_collision_policy *out_coll
) {
    arcx_path_syntax_policy syn;
    arcx_path_collision_policy col;

    switch (profile) {
        case ARCX_PATH_POLICY_POSIX_BYTES:
            syn = ARCX_SYNTAX_POSIX_BYTES;
            col = ARCX_COLL_RAW_BYTES;
            break;
        case ARCX_PATH_POLICY_NTFS_WIN32:
            syn = ARCX_SYNTAX_WIN32_STRICT;
            col = ARCX_COLL_WIN32_1TO1_LOWER;
            break;
        case ARCX_PATH_POLICY_MACOS_APFS:
            syn = ARCX_SYNTAX_POSIX_UTF8;
            col = ARCX_COLL_UNICODE_NFD_CFOLD;
            break;
        case ARCX_PATH_POLICY_CROSS_STRICT:
            syn = ARCX_SYNTAX_WIN32_STRICT;
            col = ARCX_COLL_UNICODE_NFD_CFOLD;
            break;
        default:
            return -1;
    }

    if (out_syntax != NULL) {
        *out_syntax = syn;
    }
    if (out_coll != NULL) {
        *out_coll = col;
    }
    return 0;
}

arcx_error_category arcx_path_error_category_for_subcode(int32_t code) {
    switch (code) {
        case ARCX_PERR_EMPTY_PATH:
        case ARCX_PERR_EMPTY_COMPONENTS:
        case ARCX_PERR_INVALID_ARG:
        case ARCX_PERR_FILE_TRAILING_SLASH:
            return ARCX_ERR_INVALID_ARGUMENT;
        case ARCX_PERR_EMBEDDED_NUL:
        case ARCX_PERR_BACKSLASH_SEP:
        case ARCX_PERR_WIN_DRIVE_PREFIX:
        case ARCX_PERR_ABSOLUTE_PATH:
        case ARCX_PERR_TRAVERSAL_DOT:
        case ARCX_PERR_INVALID_UTF8:
        case ARCX_PERR_WIN_ILLEGAL_CHAR:
        case ARCX_PERR_WIN_RESERVED:
        case ARCX_PERR_TRAILING_SPACE_DOT:
            return ARCX_ERR_SECURITY_REJECTED;
        case ARCX_PERR_PATH_TOO_LONG:
        case ARCX_PERR_DEPTH_EXCEEDED:
        case ARCX_PERR_ENTRIES_EXCEEDED:
        case ARCX_PERR_DIR_CHILDREN_LIMIT:
        case ARCX_PERR_HASH_PROBE_BUDGET:
        case ARCX_PERR_TRIE_NODES_EXCEEDED:
            return ARCX_ERR_RESOURCE_LIMIT;
        case ARCX_PERR_COLLISION_EXACT:
        case ARCX_PERR_COLLISION_CASE:
        case ARCX_PERR_COLLISION_UNICODE_NORM:
        case ARCX_PERR_COLLISION_FILE_DIR:
            return ARCX_ERR_CONFLICT;
        case ARCX_PERR_OOM:
        case ARCX_PERR_RNG_FAILED:
            return ARCX_ERR_INTERNAL;
        default:
            return ARCX_ERR_NONE;
    }
}

/* Decode one RFC-3629 UTF-8 scalar codepoint; returns sequence length (1..4) or 0 if invalid. */
static size_t arcx_utf8_step_rfc3629(const uint8_t *bytes, size_t len, uint32_t *out_cp) {
    if (bytes == NULL || len == 0u) {
        return 0u;
    }
    uint8_t b0 = bytes[0];
    if (b0 <= 0x7Fu) {
        if (out_cp != NULL) {
            *out_cp = (uint32_t)b0;
        }
        return 1u;
    }
    if (b0 >= 0xC2u && b0 <= 0xDFu) {
        if (len < 2u) {
            return 0u;
        }
        uint8_t b1 = bytes[1];
        if ((b1 & 0xC0u) != 0x80u) {
            return 0u;
        }
        if (out_cp != NULL) {
            *out_cp = (((uint32_t)b0 & 0x1Fu) << 6u) | ((uint32_t)b1 & 0x3Fu);
        }
        return 2u;
    }
    if (b0 >= 0xE0u && b0 <= 0xEFu) {
        if (len < 3u) {
            return 0u;
        }
        uint8_t b1 = bytes[1];
        uint8_t b2 = bytes[2];
        if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u) {
            return 0u;
        }
        if (b0 == 0xE0u && b1 < 0xA0u) {
            return 0u; /* overlong */
        }
        if (b0 == 0xEDu && b1 >= 0xA0u) {
            return 0u; /* UTF-16 surrogate U+D800..U+DFFF */
        }
        if (out_cp != NULL) {
            *out_cp = (((uint32_t)b0 & 0x0Fu) << 12u) |
                      (((uint32_t)b1 & 0x3Fu) << 6u) |
                      ((uint32_t)b2 & 0x3Fu);
        }
        return 3u;
    }
    if (b0 >= 0xF0u && b0 <= 0xF4u) {
        if (len < 4u) {
            return 0u;
        }
        uint8_t b1 = bytes[1];
        uint8_t b2 = bytes[2];
        uint8_t b3 = bytes[3];
        if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u || (b3 & 0xC0u) != 0x80u) {
            return 0u;
        }
        if (b0 == 0xF0u && b1 < 0x90u) {
            return 0u; /* overlong */
        }
        if (b0 == 0xF4u && b1 > 0x8Fu) {
            return 0u; /* > U+10FFFF */
        }
        if (out_cp != NULL) {
            *out_cp = (((uint32_t)b0 & 0x07u) << 18u) |
                      (((uint32_t)b1 & 0x3Fu) << 12u) |
                      (((uint32_t)b2 & 0x3Fu) << 6u) |
                      ((uint32_t)b3 & 0x3Fu);
        }
        return 4u;
    }
    return 0u; /* 0x80..0xC1 or >= 0xF5 */
}

int arcx_path_validate_utf8_rfc3629(const uint8_t *bytes, size_t len) {
    if (bytes == NULL && len > 0u) {
        return 0;
    }
    size_t pos = 0u;
    while (pos < len) {
        size_t adv = arcx_utf8_step_rfc3629(bytes + pos, len - pos, NULL);
        if (adv == 0u) {
            return 0;
        }
        pos += adv;
    }
    return 1;
}

void arcx_path_input_init(
    arcx_path_input *input,
    const uint8_t *raw_bytes,
    size_t raw_len,
    uint8_t is_dir
) {
    if (input == NULL) {
        return;
    }
    memset(input, 0, sizeof(*input));
    input->struct_size = (uint32_t)sizeof(*input);
    input->version = ARCX_API_DRAFT_VERSION;
    input->raw_bytes = raw_bytes;
    input->raw_len = raw_len;
    input->is_dir = is_dir ? 1u : 0u;
    input->source_encoding = (uint8_t)ARCX_PATH_SRC_BYTES;
}

arcx_path_input arcx_path_input_from_untrusted_view(
    const arcx_path_view *untrusted_view,
    uint8_t is_dir
) {
    arcx_path_input in;
    if (untrusted_view == NULL) {
        arcx_path_input_init(&in, NULL, 0u, is_dir);
    } else {
        /* Deliberately ignores untrusted_view->display_utf8 and untrusted_view->encoding */
        arcx_path_input_init(&in, untrusted_view->raw_bytes, untrusted_view->raw_len, is_dir);
    }
    return in;
}

static void arcx_append_hex_escape(char *out, size_t *pos, uint8_t b) {
    static const char hex[] = "0123456789ABCDEF";
    out[(*pos)++] = '\\';
    out[(*pos)++] = 'x';
    out[(*pos)++] = hex[(b >> 4u) & 0x0Fu];
    out[(*pos)++] = hex[b & 0x0Fu];
}

char *arcx_path_build_display_utf8(
    const uint8_t *raw_bytes,
    size_t raw_len,
    arcx_path_encoding enc
) {
    (void)enc;
    if (raw_bytes == NULL && raw_len > 0u) {
        return NULL;
    }
    if (raw_len > (SIZE_MAX - 1u) / 4u) {
        return NULL;
    }
    size_t cap = raw_len * 4u + 1u;
    char *out = (char *)arcx_path_malloc(cap);
    if (out == NULL) {
        return NULL;
    }

    size_t i = 0u;
    size_t pos = 0u;
    while (i < raw_len) {
        uint32_t cp = 0u;
        size_t adv = arcx_utf8_step_rfc3629(raw_bytes + i, raw_len - i, &cp);
        if (adv == 0u) {
            /* Invalid UTF-8 byte -> emit lossless \xHH escape */
            arcx_append_hex_escape(out, &pos, raw_bytes[i]);
            i += 1u;
            continue;
        }
        /* Escape C0 (<0x20), DEL (0x7F), and C1 controls (U+0080..U+009F) byte-by-byte */
        if (cp < 0x20u || cp == 0x7Fu || (cp >= 0x80u && cp <= 0x9Fu)) {
            for (size_t k = 0u; k < adv; k++) {
                arcx_append_hex_escape(out, &pos, raw_bytes[i + k]);
            }
            i += adv;
            continue;
        }
        memcpy(out + pos, raw_bytes + i, adv);
        pos += adv;
        i += adv;
    }
    out[pos] = '\0';
    return out;
}

void arcx_set_path_error_internal(
    arcx_error **out_err,
    int32_t subcode,
    const char *stage,
    const char *source,
    const char *message,
    const char *detail
) {
    arcx_error_category cat = arcx_path_error_category_for_subcode(subcode);
    if (cat == ARCX_ERR_NONE) {
        cat = ARCX_ERR_INTERNAL;
    }
    arcx_error_set(
        out_err,
        cat,
        subcode,
        ARCX_OS_ERR_DOMAIN_NONE,
        0,
        stage,
        source,
        message,
        detail
    );
}

static void arcx_set_path_error(
    arcx_error **out_err,
    int32_t subcode,
    const char *stage,
    const char *source,
    const char *message,
    const char *detail
) {
    arcx_set_path_error_internal(out_err, subcode, stage, source, message, detail);
}

static int arcx_is_ascii_alpha(uint8_t c) {
    return (c >= (uint8_t)'A' && c <= (uint8_t)'Z') ||
           (c >= (uint8_t)'a' && c <= (uint8_t)'z');
}

static uint8_t arcx_ascii_toupper(uint8_t c) {
    if (c >= (uint8_t)'a' && c <= (uint8_t)'z') {
        return (uint8_t)(c - ((uint8_t)'a' - (uint8_t)'A'));
    }
    return c;
}

static int arcx_has_win_illegal_char(const uint8_t *comp, size_t len) {
    for (size_t i = 0u; i < len; i++) {
        uint8_t c = comp[i];
        if (c < 0x20u) {
            return 1;
        }
        switch (c) {
            case '<':
            case '>':
            case ':':
            case '"':
            case '/':
            case '\\':
            case '|':
            case '?':
            case '*':
                return 1;
            default:
                break;
        }
    }
    return 0;
}

static int arcx_is_win_reserved_device_name(const uint8_t *comp, size_t len) {
    /* Strip after first '.' (e.g. "NUL.txt", "com1.tar.gz", "COM¹.bin") */
    size_t stem_len = len;
    for (size_t i = 0u; i < len; i++) {
        if (comp[i] == (uint8_t)'.') {
            stem_len = i;
            break;
        }
    }
    /* Strip trailing ASCII spaces on stem to block bypasses like "CON .txt" / "COM¹ .log" */
    while (stem_len > 0u && comp[stem_len - 1u] == (uint8_t)' ') {
        stem_len--;
    }

    if (stem_len == 3u) {
        uint8_t u0 = arcx_ascii_toupper(comp[0]);
        uint8_t u1 = arcx_ascii_toupper(comp[1]);
        uint8_t u2 = arcx_ascii_toupper(comp[2]);
        if ((u0 == 'C' && u1 == 'O' && u2 == 'N') ||
            (u0 == 'P' && u1 == 'R' && u2 == 'N') ||
            (u0 == 'A' && u1 == 'U' && u2 == 'X') ||
            (u0 == 'N' && u1 == 'U' && u2 == 'L')) {
            return 1;
        }
        return 0;
    }

    if (stem_len == 4u) {
        uint8_t u0 = arcx_ascii_toupper(comp[0]);
        uint8_t u1 = arcx_ascii_toupper(comp[1]);
        uint8_t u2 = arcx_ascii_toupper(comp[2]);
        uint8_t u3 = comp[3];
        if (((u0 == 'C' && u1 == 'O' && u2 == 'M') ||
             (u0 == 'L' && u1 == 'P' && u2 == 'T')) &&
            u3 >= (uint8_t)'1' && u3 <= (uint8_t)'9') {
            return 1;
        }
        return 0;
    }

    /* Check UTF-8 superscript digits ¹ (C2 B9), ² (C2 B2), ³ (C2 B3) for COM¹..COM³ / LPT¹..LPT³ */
    if (stem_len == 5u) {
        uint8_t u0 = arcx_ascii_toupper(comp[0]);
        uint8_t u1 = arcx_ascii_toupper(comp[1]);
        uint8_t u2 = arcx_ascii_toupper(comp[2]);
        if ((u0 == 'C' && u1 == 'O' && u2 == 'M') ||
            (u0 == 'L' && u1 == 'P' && u2 == 'T')) {
            if (comp[3] == 0xC2u &&
                (comp[4] == 0xB9u || comp[4] == 0xB2u || comp[4] == 0xB3u)) {
                return 1;
            }
        }
    }

    return 0;
}

static int arcx_compute_component_key(
    const uint8_t *comp,
    size_t comp_len,
    arcx_path_collision_policy col_pol,
    char **out_key,
    size_t *out_len
) {
    *out_key = NULL;
    *out_len = 0u;

    if (col_pol == ARCX_COLL_RAW_BYTES) {
        char *buf = (char *)arcx_path_malloc(comp_len + 1u);
        if (buf == NULL) {
            return ARCX_PERR_OOM;
        }
        if (comp_len > 0u) {
            memcpy(buf, comp, comp_len);
        }
        buf[comp_len] = '\0';
        *out_key = buf;
        *out_len = comp_len;
        return 0;
    }

    if (col_pol == ARCX_COLL_WIN32_1TO1_LOWER) {
        /* 1:1 per-codepoint utf8proc_tolower(); max UTF-8 codepoint length is 4 bytes */
        if (comp_len > (SIZE_MAX - 1u) / 4u) {
            return ARCX_PERR_OOM;
        }
        uint8_t *buf = (uint8_t *)arcx_path_malloc(comp_len * 4u + 1u);
        if (buf == NULL) {
            return ARCX_PERR_OOM;
        }
        size_t pos = 0u;
        const uint8_t *p = comp;
        utf8proc_ssize_t rem = (utf8proc_ssize_t)comp_len;
        while (rem > 0) {
            utf8proc_int32_t cp = 0;
            utf8proc_ssize_t adv = utf8proc_iterate(p, rem, &cp);
            if (adv <= 0 || cp < 0) {
                arcx_path_free_mem(buf);
                return ARCX_PERR_INVALID_UTF8;
            }
            utf8proc_int32_t lc = utf8proc_tolower(cp);
            utf8proc_ssize_t enc_len = utf8proc_encode_char(lc, buf + pos);
            if (enc_len <= 0) {
                arcx_path_free_mem(buf);
                return ARCX_PERR_INVALID_UTF8;
            }
            pos += (size_t)enc_len;
            p += adv;
            rem -= adv;
        }
        buf[pos] = '\0';
        *out_key = (char *)buf;
        *out_len = pos;
        return 0;
    }

    if (col_pol == ARCX_COLL_UNICODE_NFD_CFOLD) {
        utf8proc_uint8_t *mapped = NULL;
        const utf8proc_option_t opts = (utf8proc_option_t)(
            (unsigned int)UTF8PROC_STABLE |
            (unsigned int)UTF8PROC_DECOMPOSE |
            (unsigned int)UTF8PROC_CASEFOLD
        );
        utf8proc_ssize_t mlen = utf8proc_map(
            (const utf8proc_uint8_t *)comp,
            (utf8proc_ssize_t)comp_len,
            &mapped,
            opts
        );
        if (mlen < 0) {
            if (mapped != NULL) {
                utf8proc_free(mapped);
            }
            return (mlen == UTF8PROC_ERROR_NOMEM) ? ARCX_PERR_OOM : ARCX_PERR_INVALID_UTF8;
        }
        char *buf = (char *)arcx_path_malloc((size_t)mlen + 1u);
        if (buf == NULL) {
            utf8proc_free(mapped);
            return ARCX_PERR_OOM;
        }
        if (mlen > 0) {
            memcpy(buf, mapped, (size_t)mlen);
        }
        buf[mlen] = '\0';
        utf8proc_free(mapped);
        *out_key = buf;
        *out_len = (size_t)mlen;
        return 0;
    }

    return ARCX_PERR_INVALID_ARG;
}

static uint32_t arcx_effective_max_path_len(const arcx_resource_limits *limits) {
    if (limits != NULL && limits->max_path_length > 0u) {
        return limits->max_path_length;
    }
    return ARCX_PATH_DEFAULT_MAX_LENGTH;
}

static uint32_t arcx_effective_max_depth(const arcx_resource_limits *limits) {
    if (limits != NULL && limits->max_directory_depth > 0u) {
        return limits->max_directory_depth;
    }
    return ARCX_PATH_DEFAULT_MAX_DEPTH;
}

static int arcx_reserved_all_zero(const uint8_t *buf, size_t n) {
    for (size_t i = 0u; i < n; i++) {
        if (buf[i] != 0u) {
            return 0;
        }
    }
    return 1;
}

arcx_result_status arcx_prepared_path_create(
    const arcx_path_input *input,
    arcx_path_policy profile,
    const arcx_resource_limits *limits,
    arcx_prepared_path **out_path,
    arcx_error **out_err
) {
    if (out_err != NULL) {
        *out_err = NULL;
    }
    if (out_path == NULL) {
        arcx_set_path_error(
            out_err, ARCX_PERR_INVALID_ARG, "path_precheck",
            "out_path", "NULL out_path pointer", ""
        );
        return ARCX_STATUS_ERROR;
    }
    *out_path = NULL;

    arcx_path_syntax_policy syn_pol;
    arcx_path_collision_policy col_pol;
    if (arcx_path_resolve_policies(profile, &syn_pol, &col_pol) != 0) {
        arcx_set_path_error(
            out_err, ARCX_PERR_INVALID_ARG, "path_precheck",
            "profile", "Unsupported arcx_path_policy value", ""
        );
        return ARCX_STATUS_ERROR;
    }

    if (input == NULL || input->struct_size != (uint32_t)sizeof(*input) ||
        input->version != ARCX_API_DRAFT_VERSION ||
        input->is_dir > 1u ||
        input->source_encoding > (uint8_t)ARCX_PATH_SRC_WIN32_UTF16 ||
        !arcx_reserved_all_zero(input->reserved, sizeof(input->reserved))) {
        arcx_set_path_error(
            out_err, ARCX_PERR_INVALID_ARG, "path_precheck",
            "input", "Invalid or malformed arcx_path_input structure", ""
        );
        return ARCX_STATUS_ERROR;
    }

    if (input->raw_bytes == NULL) {
        arcx_set_path_error(
            out_err, ARCX_PERR_INVALID_ARG, "path_precheck",
            "input.raw_bytes", "NULL raw_bytes pointer", ""
        );
        return ARCX_STATUS_ERROR;
    }

    if (limits != NULL &&
        (limits->struct_size != (uint32_t)sizeof(*limits) ||
         limits->version != ARCX_API_DRAFT_VERSION)) {
        arcx_set_path_error(
            out_err, ARCX_PERR_INVALID_ARG, "path_precheck",
            "limits", "Invalid or malformed arcx_resource_limits structure", ""
        );
        return ARCX_STATUS_ERROR;
    }

    size_t raw_len = input->raw_len;
    if (raw_len == 0u) {
        arcx_set_path_error(
            out_err, ARCX_PERR_EMPTY_PATH, "path_precheck",
            "input.raw_len", "Archive entry path must not be empty", ""
        );
        return ARCX_STATUS_ERROR;
    }

    uint32_t max_path_len = arcx_effective_max_path_len(limits);
    if (raw_len > (size_t)max_path_len || raw_len > SIZE_MAX - 1u) {
        arcx_set_path_error(
            out_err, ARCX_PERR_PATH_TOO_LONG, "path_precheck",
            "limits.max_path_length", "Archive entry path exceeds max_path_length budget", ""
        );
        return ARCX_STATUS_ERROR;
    }

    /* Snapshot caller buffer early; subsequent steps ONLY read `pp->raw_bytes`. */
    arcx_prepared_path *pp = (arcx_prepared_path *)arcx_path_calloc(1u, sizeof(*pp));
    if (pp == NULL) {
        arcx_set_path_error(
            out_err, ARCX_PERR_OOM, "path_alloc",
            "prepared_path", "Out of memory allocating prepared path", ""
        );
        return ARCX_STATUS_ERROR;
    }
    pp->profile = profile;
    pp->syntax_policy = syn_pol;
    pp->collision_policy = col_pol;
    pp->source_encoding = (arcx_path_source_encoding)input->source_encoding;
    pp->is_dir = input->is_dir;
    pp->raw_len = raw_len;

    pp->raw_bytes = (uint8_t *)arcx_path_malloc(raw_len + 1u);
    if (pp->raw_bytes == NULL) {
        arcx_prepared_path_destroy(pp);
        arcx_set_path_error(
            out_err, ARCX_PERR_OOM, "path_alloc",
            "raw_bytes", "Out of memory copying raw_bytes snapshot", ""
        );
        return ARCX_STATUS_ERROR;
    }
    memcpy(pp->raw_bytes, input->raw_bytes, raw_len);
    pp->raw_bytes[raw_len] = 0u;

    const uint8_t *snap = pp->raw_bytes;

    /* Step 4 (UTF-8 scan) + display_utf8 generation, plus Step 3 NUL check */
    int utf8_ok = arcx_path_validate_utf8_rfc3629(snap, raw_len);
    pp->encoding = utf8_ok ? ARCX_PATH_ENC_UTF8 : ARCX_PATH_ENC_RAW_POSIX;
    pp->display_utf8 = arcx_path_build_display_utf8(snap, raw_len, pp->encoding);
    if (pp->display_utf8 == NULL) {
        arcx_prepared_path_destroy(pp);
        arcx_set_path_error(
            out_err, ARCX_PERR_OOM, "path_alloc",
            "display_utf8", "Out of memory constructing display_utf8", ""
        );
        return ARCX_STATUS_ERROR;
    }

    /* Step 3: Embedded NUL byte check (on private snapshot) */
    if (memchr(snap, '\0', raw_len) != NULL) {
        arcx_set_path_error(
            out_err, ARCX_PERR_EMBEDDED_NUL, "path_precheck",
            "raw_bytes", "Embedded NUL byte rejected in path", pp->display_utf8
        );
        arcx_prepared_path_destroy(pp);
        return ARCX_STATUS_ERROR;
    }

    /* Verify origin invariant if caller declared Win32 UTF-16LE-converted origin */
    if (pp->source_encoding == ARCX_PATH_SRC_WIN32_UTF16 && pp->encoding != ARCX_PATH_ENC_UTF8) {
        arcx_set_path_error(
            out_err, ARCX_PERR_INVALID_UTF8, "path_utf8",
            "source_encoding", "WIN32_UTF16 origin path must be valid UTF-8", pp->display_utf8
        );
        arcx_prepared_path_destroy(pp);
        return ARCX_STATUS_ERROR;
    }

    /* Step 5: Backslash and Win32 drive prefix check (enforced across all policies) */
    if (memchr(snap, '\\', raw_len) != NULL) {
        arcx_set_path_error(
            out_err, ARCX_PERR_BACKSLASH_SEP, "path_syntax",
            "raw_bytes", "Backslash separator or UNC/device path rejected", pp->display_utf8
        );
        arcx_prepared_path_destroy(pp);
        return ARCX_STATUS_ERROR;
    }
    if (raw_len >= 2u && arcx_is_ascii_alpha(snap[0]) && snap[1] == (uint8_t)':') {
        arcx_set_path_error(
            out_err, ARCX_PERR_WIN_DRIVE_PREFIX, "path_syntax",
            "raw_bytes", "Windows drive prefix rejected", pp->display_utf8
        );
        arcx_prepared_path_destroy(pp);
        return ARCX_STATUS_ERROR;
    }

    /* Step 6: All-separator zero-component check (BEFORE leading '/' absolute path check) */
    int has_non_slash = 0;
    for (size_t i = 0u; i < raw_len; i++) {
        if (snap[i] != (uint8_t)'/') {
            has_non_slash = 1;
            break;
        }
    }
    if (!has_non_slash) {
        arcx_set_path_error(
            out_err, ARCX_PERR_EMPTY_COMPONENTS, "path_syntax",
            "raw_bytes", "Path contains only separators and zero entry components", pp->display_utf8
        );
        arcx_prepared_path_destroy(pp);
        return ARCX_STATUS_ERROR;
    }

    /* Step 7: Leading '/' absolute path check */
    if (snap[0] == (uint8_t)'/') {
        arcx_set_path_error(
            out_err, ARCX_PERR_ABSOLUTE_PATH, "path_syntax",
            "raw_bytes", "Absolute leading '/' path rejected", pp->display_utf8
        );
        arcx_prepared_path_destroy(pp);
        return ARCX_STATUS_ERROR;
    }

    /* Step 8: UTF-8 policy gate */
    if (syn_pol != ARCX_SYNTAX_POSIX_BYTES && pp->encoding == ARCX_PATH_ENC_RAW_POSIX) {
        arcx_set_path_error(
            out_err, ARCX_PERR_INVALID_UTF8, "path_utf8",
            "encoding", "Non-UTF-8 raw POSIX bytes rejected by policy", pp->display_utf8
        );
        arcx_prepared_path_destroy(pp);
        return ARCX_STATUS_ERROR;
    }

    /* Step 9: Trailing slash vs is_dir consistency, duplicate slash collapse & depth check */
    int has_trailing_slash = (snap[raw_len - 1u] == (uint8_t)'/') ? 1 : 0;
    if (has_trailing_slash && pp->is_dir == 0u) {
        arcx_set_path_error(
            out_err, ARCX_PERR_FILE_TRAILING_SLASH, "path_syntax",
            "is_dir", "Non-directory entry cannot have a trailing '/'", pp->display_utf8
        );
        arcx_prepared_path_destroy(pp);
        return ARCX_STATUS_ERROR;
    }

    size_t comp_count = 0u;
    size_t idx = 0u;
    while (idx < raw_len) {
        while (idx < raw_len && snap[idx] == (uint8_t)'/') {
            idx++;
        }
        if (idx >= raw_len) {
            break;
        }
        while (idx < raw_len && snap[idx] != (uint8_t)'/') {
            idx++;
        }
        comp_count++;
    }

    uint32_t max_depth = arcx_effective_max_depth(limits);
    if (comp_count == 0u) {
        arcx_set_path_error(
            out_err, ARCX_PERR_EMPTY_COMPONENTS, "path_syntax",
            "components", "Path resolved to zero components", pp->display_utf8
        );
        arcx_prepared_path_destroy(pp);
        return ARCX_STATUS_ERROR;
    }
    if (comp_count > (size_t)max_depth) {
        arcx_set_path_error(
            out_err, ARCX_PERR_DEPTH_EXCEEDED, "path_syntax",
            "limits.max_directory_depth", "Path directory depth exceeds limit", pp->display_utf8
        );
        arcx_prepared_path_destroy(pp);
        return ARCX_STATUS_ERROR;
    }

    /* Step 10 & 11: Validate components and populate `comps` */
    pp->comps = (arcx_path_component *)arcx_path_calloc(comp_count, sizeof(*pp->comps));
    if (pp->comps == NULL) {
        arcx_prepared_path_destroy(pp);
        arcx_set_path_error(
            out_err, ARCX_PERR_OOM, "path_alloc",
            "comps", "Out of memory allocating component table", ""
        );
        return ARCX_STATUS_ERROR;
    }
    pp->comp_count = comp_count;

    size_t ci = 0u;
    idx = 0u;
    while (idx < raw_len) {
        while (idx < raw_len && snap[idx] == (uint8_t)'/') {
            idx++;
        }
        if (idx >= raw_len) {
            break;
        }
        size_t start = idx;
        while (idx < raw_len && snap[idx] != (uint8_t)'/') {
            idx++;
        }
        size_t clen = idx - start;
        const uint8_t *comp = snap + start;

        if ((clen == 1u && comp[0] == (uint8_t)'.') ||
            (clen == 2u && comp[0] == (uint8_t)'.' && comp[1] == (uint8_t)'.')) {
            arcx_set_path_error(
                out_err, ARCX_PERR_TRAVERSAL_DOT, "path_syntax",
                "component", "Dot or parent traversal component rejected", pp->display_utf8
            );
            arcx_prepared_path_destroy(pp);
            return ARCX_STATUS_ERROR;
        }

        if (syn_pol == ARCX_SYNTAX_WIN32_STRICT) {
            if (comp[clen - 1u] == (uint8_t)' ' || comp[clen - 1u] == (uint8_t)'.') {
                arcx_set_path_error(
                    out_err, ARCX_PERR_TRAILING_SPACE_DOT, "path_syntax",
                    "component", "Trailing space or dot rejected by Win32 syntax", pp->display_utf8
                );
                arcx_prepared_path_destroy(pp);
                return ARCX_STATUS_ERROR;
            }
            if (arcx_has_win_illegal_char(comp, clen)) {
                arcx_set_path_error(
                    out_err, ARCX_PERR_WIN_ILLEGAL_CHAR, "path_syntax",
                    "component", "Illegal Windows character rejected in component", pp->display_utf8
                );
                arcx_prepared_path_destroy(pp);
                return ARCX_STATUS_ERROR;
            }
            if (arcx_is_win_reserved_device_name(comp, clen)) {
                arcx_set_path_error(
                    out_err, ARCX_PERR_WIN_RESERVED, "path_syntax",
                    "component", "Windows reserved device name rejected in component", pp->display_utf8
                );
                arcx_prepared_path_destroy(pp);
                return ARCX_STATUS_ERROR;
            }
        }

        pp->comps[ci].raw_comp = comp;
        pp->comps[ci].raw_comp_len = clen;

        /* Step 12: Per-component collision key calculation */
        int kerr = arcx_compute_component_key(
            comp, clen, col_pol,
            &pp->comps[ci].coll_key, &pp->comps[ci].coll_key_len
        );
        if (kerr != 0) {
            const char *detail = (kerr == ARCX_PERR_OOM) ? "" : pp->display_utf8;
            arcx_set_path_error(
                out_err, kerr, (kerr == ARCX_PERR_OOM) ? "path_alloc" : "path_utf8",
                "coll_key",
                (kerr == ARCX_PERR_OOM) ? "Out of memory computing collision key" : "Failed computing Unicode collision key",
                detail
            );
            arcx_prepared_path_destroy(pp);
            return ARCX_STATUS_ERROR;
        }
        ci++;
    }

    *out_path = pp;
    return ARCX_STATUS_OK;
}

arcx_path_view arcx_prepared_path_as_view(const arcx_prepared_path *path) {
    arcx_path_view view;
    if (path == NULL) {
        view.raw_bytes = NULL;
        view.raw_len = 0u;
        view.encoding = ARCX_PATH_ENC_UNKNOWN;
        view.display_utf8 = NULL;
        return view;
    }
    view.raw_bytes = path->raw_bytes;
    view.raw_len = path->raw_len;
    view.encoding = path->encoding;
    view.display_utf8 = path->display_utf8;
    return view;
}

void arcx_prepared_path_destroy(arcx_prepared_path *path) {
    if (path == NULL) {
        return;
    }
    if (path->comps != NULL) {
        for (size_t i = 0u; i < path->comp_count; i++) {
            arcx_path_free_mem(path->comps[i].coll_key);
            path->comps[i].coll_key = NULL;
        }
        arcx_path_free_mem(path->comps);
        path->comps = NULL;
    }
    arcx_path_free_mem(path->display_utf8);
    arcx_path_free_mem(path->raw_bytes);
    path->display_utf8 = NULL;
    path->raw_bytes = NULL;
    path->raw_len = 0u;
    path->comp_count = 0u;
    arcx_path_free_mem(path);
}
