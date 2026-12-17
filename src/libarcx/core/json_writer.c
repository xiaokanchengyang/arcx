#include "core/json_writer.h"
#include "arcx/version.h"
#include "core/error_internal.h"
#include "path/path_internal.h"

#include <stdlib.h>
#include <string.h>

#define ARCX_JSON_STAGE_CAP 256u

typedef struct arcx_json_frame {
    arcx_json_container_kind kind;
    uint8_t has_elements;
    uint8_t expect_value;
} arcx_json_frame;

struct arcx_json_writer {
    arcx_json_sink_write_fn write_fn;
    void *user_data;
    arcx_json_buffer *attached_buf; /* borrowed non-owning pointer when created via create_buffer */
    arcx_json_doc_state doc_state;
    uint32_t max_depth;
    uint32_t depth;
    arcx_json_frame *frames;
    char stage[ARCX_JSON_STAGE_CAP];
    size_t stage_len;
    uint8_t sink_failed;         /* permanent across reset(): set on any sink/buffer failure */
    uint8_t has_emitted_bytes;   /* non-zero once bytes were committed to external/attached sink */
    uint8_t finished;            /* 1 once finish() completed & flushed root doc */
    uint8_t envelope_active;     /* 1 after envelope_begin_data() opens root + data */
    uint8_t envelope_ending;     /* internal guard while envelope_end() closes data/root */
    uint8_t envelope_ended;      /* 1 once envelope_end() began emitting warnings/errors */
    uint8_t envelope_corrupted;  /* 1 if caller manually closed data/root before envelope_end() */
};

static arcx_json_alloc_hooks g_json_alloc_hooks = { NULL, NULL, NULL, NULL };

void arcx_json_set_alloc_hooks_for_test(const arcx_json_alloc_hooks *hooks) {
    if (hooks == NULL) {
        g_json_alloc_hooks.alloc_fn = NULL;
        g_json_alloc_hooks.realloc_fn = NULL;
        g_json_alloc_hooks.free_fn = NULL;
        g_json_alloc_hooks.user_data = NULL;
    } else {
        g_json_alloc_hooks = *hooks;
    }
}

static void *arcx_json_malloc(size_t size) {
    size_t req = (size > 0u) ? size : 1u;
    if (g_json_alloc_hooks.alloc_fn != NULL) {
        return g_json_alloc_hooks.alloc_fn(req, g_json_alloc_hooks.user_data);
    }
    return malloc(req);
}

static void *arcx_json_realloc(void *ptr, size_t new_size) {
    size_t req = (new_size > 0u) ? new_size : 1u;
    if (g_json_alloc_hooks.realloc_fn != NULL) {
        return g_json_alloc_hooks.realloc_fn(ptr, req, g_json_alloc_hooks.user_data);
    }
    return realloc(ptr, req);
}

static void arcx_json_free_mem(void *ptr) {
    if (ptr == NULL) {
        return;
    }
    if (g_json_alloc_hooks.free_fn != NULL) {
        g_json_alloc_hooks.free_fn(ptr, g_json_alloc_hooks.user_data);
    } else {
        free(ptr);
    }
}

static arcx_result_status arcx_json_fail_sticky(
    arcx_json_writer *w,
    arcx_error **out_err,
    arcx_error_category cat,
    int32_t code,
    const char *source,
    const char *msg
) {
    if (w != NULL) {
        w->doc_state = ARCX_JSON_DOC_ERROR;
    }
    arcx_error_set(
        out_err,
        cat,
        code,
        ARCX_OS_ERR_DOMAIN_NONE,
        0,
        "json_writer",
        source,
        msg,
        ""
    );
    return ARCX_STATUS_ERROR;
}

static arcx_result_status arcx_json_check_ready(
    arcx_json_writer *w,
    arcx_error **out_err,
    const char *source
) {
    if (out_err != NULL) {
        *out_err = NULL;
    }
    if (w == NULL) {
        arcx_error_set(
            out_err,
            ARCX_ERR_INVALID_ARGUMENT,
            -1,
            ARCX_OS_ERR_DOMAIN_NONE,
            0,
            "json_writer",
            source,
            "NULL JSON writer",
            ""
        );
        return ARCX_STATUS_ERROR;
    }
    if (w->sink_failed != 0u || w->doc_state == ARCX_JSON_DOC_ERROR) {
        arcx_error_set(
            out_err,
            ARCX_ERR_INVALID_ARGUMENT,
            -2,
            ARCX_OS_ERR_DOMAIN_NONE,
            0,
            "json_writer",
            source,
            "JSON writer is in sticky error state",
            ""
        );
        return ARCX_STATUS_ERROR;
    }
    return ARCX_STATUS_OK;
}

/* --------------------- Bounded Growable Buffer --------------------- */

arcx_result_status arcx_json_buffer_init(
    arcx_json_buffer *buf,
    size_t initial_capacity,
    size_t max_capacity,
    arcx_error **out_err
) {
    if (out_err != NULL) {
        *out_err = NULL;
    }
    if (buf == NULL || max_capacity == 0u || max_capacity > SIZE_MAX - 1u ||
        initial_capacity > max_capacity) {
        arcx_error_set(
            out_err,
            ARCX_ERR_INVALID_ARGUMENT,
            -10,
            ARCX_OS_ERR_DOMAIN_NONE,
            0,
            "json_buffer_init",
            "bounds",
            "Invalid JSON buffer capacity parameters",
            ""
        );
        return ARCX_STATUS_ERROR;
    }

    memset(buf, 0, sizeof(*buf));
    buf->max_capacity = max_capacity;

    if (initial_capacity > 0u) {
        size_t alloc_bytes = initial_capacity + 1u;
        buf->data = (char *)arcx_json_malloc(alloc_bytes);
        if (buf->data == NULL) {
            arcx_error_set(
                out_err,
                ARCX_ERR_INTERNAL,
                -11,
                ARCX_OS_ERR_DOMAIN_NONE,
                0,
                "json_buffer_init",
                "malloc",
                "Out of memory allocating JSON buffer",
                ""
            );
            return ARCX_STATUS_ERROR;
        }
        buf->data[0] = '\0';
        buf->capacity = initial_capacity;
    }
    return ARCX_STATUS_OK;
}

void arcx_json_buffer_clear(arcx_json_buffer *buf) {
    if (buf == NULL) {
        return;
    }
    buf->len = 0u;
    if (buf->data != NULL) {
        buf->data[0] = '\0';
    }
}

void arcx_json_buffer_destroy(arcx_json_buffer *buf) {
    if (buf == NULL) {
        return;
    }
    arcx_json_free_mem(buf->data);
    buf->data = NULL;
    buf->len = 0u;
    buf->capacity = 0u;
    buf->max_capacity = 0u;
}

static arcx_result_status arcx_json_buffer_append(
    arcx_json_buffer *buf,
    const uint8_t *bytes,
    size_t len,
    arcx_error **out_err
) {
    if (len == 0u) {
        return ARCX_STATUS_OK;
    }
    if (buf->len > buf->max_capacity || len > buf->max_capacity - buf->len) {
        arcx_error_set(
            out_err,
            ARCX_ERR_RESOURCE_LIMIT,
            -12,
            ARCX_OS_ERR_DOMAIN_NONE,
            0,
            "json_buffer_append",
            "max_capacity",
            "JSON buffer maximum capacity exceeded",
            ""
        );
        return ARCX_STATUS_ERROR;
    }

    size_t required = buf->len + len;
    if (required > buf->capacity) {
        size_t new_cap = (buf->capacity > 0u) ? buf->capacity : 256u;
        if (new_cap > buf->max_capacity) {
            new_cap = buf->max_capacity;
        }
        while (new_cap < required) {
            if (new_cap > buf->max_capacity / 2u) {
                new_cap = buf->max_capacity;
            } else {
                new_cap *= 2u;
            }
        }
        size_t alloc_bytes = new_cap + 1u;
        char *grown = (char *)arcx_json_realloc(buf->data, alloc_bytes);
        if (grown == NULL) {
            arcx_error_set(
                out_err,
                ARCX_ERR_INTERNAL,
                -13,
                ARCX_OS_ERR_DOMAIN_NONE,
                0,
                "json_buffer_append",
                "realloc",
                "Out of memory growing JSON buffer",
                ""
            );
            return ARCX_STATUS_ERROR;
        }
        buf->data = grown;
        buf->capacity = new_cap;
    }

    memcpy(buf->data + buf->len, bytes, len);
    buf->len += len;
    buf->data[buf->len] = '\0';
    return ARCX_STATUS_OK;
}

static arcx_result_status arcx_json_buffer_sink_write(
    const void *data,
    size_t len,
    size_t *out_written,
    void *user_data
) {
    arcx_json_buffer *buf = (arcx_json_buffer *)user_data;
    if (buf == NULL || out_written == NULL) {
        return ARCX_STATUS_ERROR;
    }
    *out_written = 0u;
    if (arcx_json_buffer_append(buf, (const uint8_t *)data, len, NULL) != ARCX_STATUS_OK) {
        return ARCX_STATUS_ERROR;
    }
    *out_written = len;
    return ARCX_STATUS_OK;
}

/* --------------------- Low-Level Sink Flushing --------------------- */

static arcx_result_status arcx_json_sink_write_all(
    arcx_json_writer *w,
    const uint8_t *bytes,
    size_t len,
    arcx_error **out_err
) {
    if (len == 0u) {
        return ARCX_STATUS_OK;
    }
    if (w->sink_failed != 0u || w->doc_state == ARCX_JSON_DOC_ERROR) {
        return ARCX_STATUS_ERROR;
    }
    if (w->attached_buf != NULL) {
        if (arcx_json_buffer_append(w->attached_buf, bytes, len, out_err) != ARCX_STATUS_OK) {
            /* Preserve RESOURCE_LIMIT / INTERNAL error category produced by buffer_append */
            w->sink_failed = 1u;
            w->doc_state = ARCX_JSON_DOC_ERROR;
            return ARCX_STATUS_ERROR;
        }
        w->has_emitted_bytes = 1u;
        return ARCX_STATUS_OK;
    }
    size_t rem = len;
    const uint8_t *ptr = bytes;
    while (rem > 0u) {
        size_t written = 0u;
        arcx_result_status st = w->write_fn(ptr, rem, &written, w->user_data);
        if (st != ARCX_STATUS_OK) {
            w->sink_failed = 1u;
            return arcx_json_fail_sticky(
                w, out_err, ARCX_ERR_IO, -20, "sink_write", "JSON sink write callback failed"
            );
        }
        if (written == 0u) {
            w->sink_failed = 1u;
            return arcx_json_fail_sticky(
                w, out_err, ARCX_ERR_IO, -21, "sink_write", "JSON sink reported 0 written bytes"
            );
        }
        if (written > rem) {
            w->sink_failed = 1u;
            return arcx_json_fail_sticky(
                w, out_err, ARCX_ERR_INTERNAL, -22, "sink_write", "JSON sink overrun violation"
            );
        }
        w->has_emitted_bytes = 1u;
        ptr += written;
        rem -= written;
    }
    return ARCX_STATUS_OK;
}

static arcx_result_status arcx_json_flush_stage(arcx_json_writer *w, arcx_error **out_err) {
    if (w->stage_len == 0u) {
        return ARCX_STATUS_OK;
    }
    if (w->sink_failed != 0u || w->doc_state == ARCX_JSON_DOC_ERROR) {
        return ARCX_STATUS_ERROR;
    }
    size_t to_flush = w->stage_len;
    w->stage_len = 0u;
    return arcx_json_sink_write_all(w, (const uint8_t *)w->stage, to_flush, out_err);
}

static arcx_result_status arcx_json_emit_bytes(
    arcx_json_writer *w,
    const char *bytes,
    size_t len,
    arcx_error **out_err
) {
    if (len == 0u) {
        return ARCX_STATUS_OK;
    }
    if (w->sink_failed != 0u || w->doc_state == ARCX_JSON_DOC_ERROR) {
        return ARCX_STATUS_ERROR;
    }
    if (len <= sizeof(w->stage) - w->stage_len) {
        memcpy(w->stage + w->stage_len, bytes, len);
        w->stage_len += len;
        return ARCX_STATUS_OK;
    }
    if (arcx_json_flush_stage(w, out_err) != ARCX_STATUS_OK) {
        return ARCX_STATUS_ERROR;
    }
    if (len <= sizeof(w->stage)) {
        memcpy(w->stage, bytes, len);
        w->stage_len = len;
        return ARCX_STATUS_OK;
    }
    return arcx_json_sink_write_all(w, (const uint8_t *)bytes, len, out_err);
}

static arcx_result_status arcx_json_emit_char(
    arcx_json_writer *w,
    char ch,
    arcx_error **out_err
) {
    return arcx_json_emit_bytes(w, &ch, 1u, out_err);
}

/* --------------------- Lifecycle --------------------- */

static arcx_result_status arcx_json_writer_create_impl(
    arcx_json_sink_write_fn write_fn,
    void *user_data,
    arcx_json_buffer *attached_buf,
    uint32_t max_depth,
    arcx_json_writer **out_writer,
    arcx_error **out_err
) {
    if (out_err != NULL) {
        *out_err = NULL;
    }
    if (out_writer != NULL) {
        *out_writer = NULL;
    }
    if (out_writer == NULL || write_fn == NULL || max_depth > ARCX_JSON_HARD_MAX_DEPTH) {
        arcx_error_set(
            out_err,
            ARCX_ERR_INVALID_ARGUMENT,
            -30,
            ARCX_OS_ERR_DOMAIN_NONE,
            0,
            "json_writer_create",
            "args",
            "Invalid JSON writer creation arguments",
            ""
        );
        return ARCX_STATUS_ERROR;
    }

    uint32_t eff_depth = (max_depth == 0u) ? ARCX_JSON_DEFAULT_MAX_DEPTH : max_depth;
    _Static_assert(ARCX_JSON_HARD_MAX_DEPTH <= 65536u, "JSON max depth must avoid stack byte overflow");

    arcx_json_writer *w = (arcx_json_writer *)arcx_json_malloc(sizeof(*w));
    if (w == NULL) {
        arcx_error_set(
            out_err,
            ARCX_ERR_INTERNAL,
            -32,
            ARCX_OS_ERR_DOMAIN_NONE,
            0,
            "json_writer_create",
            "malloc",
            "Out of memory allocating JSON writer",
            ""
        );
        return ARCX_STATUS_ERROR;
    }
    memset(w, 0, sizeof(*w));

    w->frames = (arcx_json_frame *)arcx_json_malloc((size_t)eff_depth * sizeof(arcx_json_frame));
    if (w->frames == NULL) {
        arcx_json_free_mem(w);
        arcx_error_set(
            out_err,
            ARCX_ERR_INTERNAL,
            -33,
            ARCX_OS_ERR_DOMAIN_NONE,
            0,
            "json_writer_create",
            "malloc",
            "Out of memory allocating JSON frame stack",
            ""
        );
        return ARCX_STATUS_ERROR;
    }
    memset(w->frames, 0, (size_t)eff_depth * sizeof(arcx_json_frame));

    w->write_fn = write_fn;
    w->user_data = user_data;
    w->attached_buf = attached_buf;
    w->doc_state = ARCX_JSON_DOC_INITIAL;
    w->max_depth = eff_depth;
    w->depth = 0u;
    w->stage_len = 0u;
    w->sink_failed = 0u;
    w->has_emitted_bytes = 0u;
    w->finished = 0u;
    w->envelope_active = 0u;
    w->envelope_ending = 0u;
    w->envelope_ended = 0u;
    w->envelope_corrupted = 0u;

    *out_writer = w;
    return ARCX_STATUS_OK;
}

arcx_result_status arcx_json_writer_create_callback(
    arcx_json_sink_write_fn write_fn,
    void *user_data,
    uint32_t max_depth,
    arcx_json_writer **out_writer,
    arcx_error **out_err
) {
    return arcx_json_writer_create_impl(
        write_fn, user_data, NULL, max_depth, out_writer, out_err
    );
}

static int arcx_json_buffer_validate_fresh(const arcx_json_buffer *buf) {
    if (buf == NULL || buf->max_capacity == 0u || buf->max_capacity > SIZE_MAX - 1u) {
        return 0;
    }
    if (buf->len != 0u || buf->len > buf->capacity || buf->capacity > buf->max_capacity) {
        return 0;
    }
    if (buf->capacity == 0u) {
        return (buf->data == NULL) ? 1 : 0;
    }
    if (buf->data == NULL || buf->data[0] != '\0') {
        return 0;
    }
    return 1;
}

arcx_result_status arcx_json_writer_create_buffer(
    arcx_json_buffer *buf,
    uint32_t max_depth,
    arcx_json_writer **out_writer,
    arcx_error **out_err
) {
    if (out_err != NULL) {
        *out_err = NULL;
    }
    if (out_writer != NULL) {
        *out_writer = NULL;
    }
    if (!arcx_json_buffer_validate_fresh(buf)) {
        arcx_error_set(
            out_err,
            ARCX_ERR_INVALID_ARGUMENT,
            -34,
            ARCX_OS_ERR_DOMAIN_NONE,
            0,
            "json_writer_create_buffer",
            "buf",
            "Invalid or non-empty JSON buffer preconditions",
            ""
        );
        return ARCX_STATUS_ERROR;
    }
    return arcx_json_writer_create_impl(
        arcx_json_buffer_sink_write, buf, buf, max_depth, out_writer, out_err
    );
}

void arcx_json_writer_destroy(arcx_json_writer *writer) {
    if (writer == NULL) {
        return;
    }
    arcx_json_free_mem(writer->frames);
    writer->frames = NULL;
    arcx_json_free_mem(writer);
}

arcx_result_status arcx_json_writer_reset(
    arcx_json_writer *writer,
    arcx_error **out_err
) {
    if (out_err != NULL) {
        *out_err = NULL;
    }
    if (writer == NULL) {
        arcx_error_set(
            out_err,
            ARCX_ERR_INVALID_ARGUMENT,
            -35,
            ARCX_OS_ERR_DOMAIN_NONE,
            0,
            "json_writer_reset",
            "writer",
            "NULL JSON writer",
            ""
        );
        return ARCX_STATUS_ERROR;
    }
    /* P1-01: sink failures are permanent and cannot be cleared by reset(). */
    if (writer->sink_failed != 0u) {
        return arcx_json_fail_sticky(
            writer,
            out_err,
            ARCX_ERR_IO,
            -37,
            "sink_failed",
            "JSON sink failed permanently; writer cannot be reset"
        );
    }
    /* P1-02: callback sink cannot un-emit already-committed external bytes. */
    if (writer->attached_buf == NULL && writer->has_emitted_bytes != 0u) {
        return arcx_json_fail_sticky(
            writer,
            out_err,
            ARCX_ERR_INVALID_ARGUMENT,
            -38,
            "callback_already_emitted",
            "Cannot reset callback JSON writer after bytes have been committed to sink"
        );
    }
    writer->doc_state = ARCX_JSON_DOC_INITIAL;
    writer->depth = 0u;
    writer->stage_len = 0u;
    writer->finished = 0u;
    writer->envelope_active = 0u;
    writer->envelope_ending = 0u;
    writer->envelope_ended = 0u;
    writer->envelope_corrupted = 0u;
    if (writer->max_depth > 0u && writer->frames != NULL) {
        memset(writer->frames, 0, (size_t)writer->max_depth * sizeof(arcx_json_frame));
    }
    if (writer->attached_buf != NULL) {
        arcx_json_buffer_clear(writer->attached_buf);
        writer->has_emitted_bytes = 0u;
    }
    return ARCX_STATUS_OK;
}

arcx_result_status arcx_json_writer_finish(
    arcx_json_writer *writer,
    arcx_error **out_err
) {
    if (arcx_json_check_ready(writer, out_err, "finish") != ARCX_STATUS_OK) {
        return ARCX_STATUS_ERROR;
    }
    if (writer->depth != 0u || writer->doc_state != ARCX_JSON_DOC_COMPLETE) {
        return arcx_json_fail_sticky(
            writer,
            out_err,
            ARCX_ERR_INVALID_ARGUMENT,
            -36,
            "finish",
            "Incomplete JSON document (unclosed container or empty stream)"
        );
    }
    if (writer->finished != 0u) {
        /* Explicit idempotent no-op after successful finish() */
        return ARCX_STATUS_OK;
    }
    if (arcx_json_flush_stage(writer, out_err) != ARCX_STATUS_OK) {
        return ARCX_STATUS_ERROR;
    }
    writer->finished = 1u;
    return ARCX_STATUS_OK;
}

arcx_json_doc_state arcx_json_writer_get_state(const arcx_json_writer *writer) {
    return (writer != NULL) ? writer->doc_state : ARCX_JSON_DOC_ERROR;
}

uint32_t arcx_json_writer_get_depth(const arcx_json_writer *writer) {
    return (writer != NULL) ? writer->depth : 0u;
}

int arcx_json_writer_has_error(const arcx_json_writer *writer) {
    return (writer == NULL || writer->sink_failed != 0u ||
            writer->doc_state == ARCX_JSON_DOC_ERROR) ? 1 : 0;
}

/* --------------------- State Machine Transitions --------------------- */

static arcx_result_status arcx_json_prepare_value_slot(
    arcx_json_writer *w,
    int is_container,
    arcx_error **out_err
) {
    if (arcx_json_check_ready(w, out_err, "value_slot") != ARCX_STATUS_OK) {
        return ARCX_STATUS_ERROR;
    }

    if (w->depth == 0u) {
        if (w->doc_state == ARCX_JSON_DOC_COMPLETE) {
            return arcx_json_fail_sticky(
                w,
                out_err,
                ARCX_ERR_INVALID_ARGUMENT,
                -40,
                "multi_document",
                "Cannot write multiple JSON documents without explicit reset()"
            );
        }
        if (!is_container) {
            w->doc_state = ARCX_JSON_DOC_COMPLETE;
        }
        return ARCX_STATUS_OK;
    }

    arcx_json_frame *top = &w->frames[w->depth - 1u];
    if (top->kind == ARCX_JSON_CONTAINER_OBJECT) {
        if (top->expect_value == 0u) {
            return arcx_json_fail_sticky(
                w,
                out_err,
                ARCX_ERR_INVALID_ARGUMENT,
                -41,
                "object_expect_key",
                "JSON Object expects key before value"
            );
        }
        top->expect_value = 0u;
        return ARCX_STATUS_OK;
    }

    /* Array element */
    if (top->has_elements != 0u) {
        if (arcx_json_emit_char(w, ',', out_err) != ARCX_STATUS_OK) {
            return ARCX_STATUS_ERROR;
        }
    }
    top->has_elements = 1u;
    return ARCX_STATUS_OK;
}

/* Emit a strictly validated UTF-8 RFC 8259 string literal (including quotes). */
static arcx_result_status arcx_json_emit_escaped_string(
    arcx_json_writer *w,
    const char *str,
    size_t len,
    arcx_error **out_err
) {
    static const char k_hex[] = "0123456789abcdef";

    if (str == NULL) {
        return arcx_json_fail_sticky(
            w, out_err, ARCX_ERR_INVALID_ARGUMENT, -50, "string", "NULL string pointer"
        );
    }
    /* Reuse P1-02B RFC-3629 UTF-8 validator strictly BEFORE emitting any byte */
    if (arcx_path_validate_utf8_rfc3629((const uint8_t *)str, len) != 1) {
        return arcx_json_fail_sticky(
            w, out_err, ARCX_ERR_INVALID_ARGUMENT, -51, "utf8", "Invalid UTF-8 byte sequence in JSON string"
        );
    }

    if (arcx_json_emit_char(w, '"', out_err) != ARCX_STATUS_OK) {
        return ARCX_STATUS_ERROR;
    }

    size_t run_start = 0u;
    for (size_t i = 0u; i < len; ++i) {
        uint8_t b = (uint8_t)str[i];
        const char *esc = NULL;
        size_t esc_len = 0u;
        char ubuf[6];

        if (b == '"') {
            esc = "\\\"";
            esc_len = 2u;
        } else if (b == '\\') {
            esc = "\\\\";
            esc_len = 2u;
        } else if (b == '\b') {
            esc = "\\b";
            esc_len = 2u;
        } else if (b == '\f') {
            esc = "\\f";
            esc_len = 2u;
        } else if (b == '\n') {
            esc = "\\n";
            esc_len = 2u;
        } else if (b == '\r') {
            esc = "\\r";
            esc_len = 2u;
        } else if (b == '\t') {
            esc = "\\t";
            esc_len = 2u;
        } else if (b < 0x20u) {
            ubuf[0] = '\\';
            ubuf[1] = 'u';
            ubuf[2] = '0';
            ubuf[3] = '0';
            ubuf[4] = k_hex[(b >> 4u) & 0x0Fu];
            ubuf[5] = k_hex[b & 0x0Fu];
            esc = ubuf;
            esc_len = 6u;
        }

        if (esc != NULL) {
            if (i > run_start) {
                if (arcx_json_emit_bytes(w, str + run_start, i - run_start, out_err) != ARCX_STATUS_OK) {
                    return ARCX_STATUS_ERROR;
                }
            }
            if (arcx_json_emit_bytes(w, esc, esc_len, out_err) != ARCX_STATUS_OK) {
                return ARCX_STATUS_ERROR;
            }
            run_start = i + 1u;
        }
    }

    if (len > run_start) {
        if (arcx_json_emit_bytes(w, str + run_start, len - run_start, out_err) != ARCX_STATUS_OK) {
            return ARCX_STATUS_ERROR;
        }
    }
    return arcx_json_emit_char(w, '"', out_err);
}

/* --------------------- Public-Internal Containers --------------------- */

static arcx_result_status arcx_json_begin_container(
    arcx_json_writer *w,
    arcx_json_container_kind kind,
    char open_ch,
    arcx_error **out_err
) {
    if (arcx_json_prepare_value_slot(w, 1, out_err) != ARCX_STATUS_OK) {
        return ARCX_STATUS_ERROR;
    }
    if (w->depth >= w->max_depth) {
        return arcx_json_fail_sticky(
            w,
            out_err,
            ARCX_ERR_RESOURCE_LIMIT,
            -42,
            "max_depth",
            "JSON container nesting depth exceeded max_depth"
        );
    }
    if (arcx_json_emit_char(w, open_ch, out_err) != ARCX_STATUS_OK) {
        return ARCX_STATUS_ERROR;
    }
    arcx_json_frame *f = &w->frames[w->depth];
    f->kind = kind;
    f->has_elements = 0u;
    f->expect_value = 0u;
    w->depth += 1u;
    w->doc_state = ARCX_JSON_DOC_IN_CONTAINER;
    return ARCX_STATUS_OK;
}

static arcx_result_status arcx_json_end_container(
    arcx_json_writer *w,
    arcx_json_container_kind kind,
    char close_ch,
    arcx_error **out_err
) {
    if (arcx_json_check_ready(w, out_err, "end_container") != ARCX_STATUS_OK) {
        return ARCX_STATUS_ERROR;
    }
    if (w->depth == 0u) {
        return arcx_json_fail_sticky(
            w,
            out_err,
            ARCX_ERR_INVALID_ARGUMENT,
            -43,
            "end_container",
            "No open JSON container to close"
        );
    }
    arcx_json_frame *top = &w->frames[w->depth - 1u];
    if (top->kind != kind) {
        return arcx_json_fail_sticky(
            w,
            out_err,
            ARCX_ERR_INVALID_ARGUMENT,
            -44,
            "end_container",
            "Mismatched JSON container end (Object vs Array)"
        );
    }
    if (kind == ARCX_JSON_CONTAINER_OBJECT && top->expect_value != 0u) {
        return arcx_json_fail_sticky(
            w,
            out_err,
            ARCX_ERR_INVALID_ARGUMENT,
            -45,
            "end_object",
            "JSON Object missing value for last key"
        );
    }
    if (arcx_json_emit_char(w, close_ch, out_err) != ARCX_STATUS_OK) {
        return ARCX_STATUS_ERROR;
    }
    w->depth -= 1u;
    if (w->depth == 0u) {
        w->doc_state = ARCX_JSON_DOC_COMPLETE;
    }
    return ARCX_STATUS_OK;
}

arcx_result_status arcx_json_begin_object(arcx_json_writer *writer, arcx_error **out_err) {
    return arcx_json_begin_container(writer, ARCX_JSON_CONTAINER_OBJECT, '{', out_err);
}

arcx_result_status arcx_json_end_object(arcx_json_writer *writer, arcx_error **out_err) {
    if (writer != NULL && writer->envelope_active != 0u && writer->envelope_ending == 0u &&
        writer->depth <= 2u) {
        /* Caller manually closed `data` or root object outside envelope_end() */
        writer->envelope_corrupted = 1u;
    }
    return arcx_json_end_container(writer, ARCX_JSON_CONTAINER_OBJECT, '}', out_err);
}

arcx_result_status arcx_json_begin_array(arcx_json_writer *writer, arcx_error **out_err) {
    return arcx_json_begin_container(writer, ARCX_JSON_CONTAINER_ARRAY, '[', out_err);
}

arcx_result_status arcx_json_end_array(arcx_json_writer *writer, arcx_error **out_err) {
    return arcx_json_end_container(writer, ARCX_JSON_CONTAINER_ARRAY, ']', out_err);
}

/* --------------------- Keys & Values --------------------- */

arcx_result_status arcx_json_write_key_n(
    arcx_json_writer *writer,
    const char *key,
    size_t key_len,
    arcx_error **out_err
) {
    if (arcx_json_check_ready(writer, out_err, "write_key") != ARCX_STATUS_OK) {
        return ARCX_STATUS_ERROR;
    }
    if (writer->depth == 0u) {
        return arcx_json_fail_sticky(
            writer, out_err, ARCX_ERR_INVALID_ARGUMENT, -46, "write_key", "Cannot write object key at root"
        );
    }
    arcx_json_frame *top = &writer->frames[writer->depth - 1u];
    if (top->kind != ARCX_JSON_CONTAINER_OBJECT) {
        return arcx_json_fail_sticky(
            writer, out_err, ARCX_ERR_INVALID_ARGUMENT, -47, "write_key", "Cannot write object key inside Array"
        );
    }
    if (top->expect_value != 0u) {
        return arcx_json_fail_sticky(
            writer, out_err, ARCX_ERR_INVALID_ARGUMENT, -48, "write_key", "Expected value after previous key"
        );
    }

    /* Validate key UTF-8 BEFORE emitting comma so invalid key never leaves dangling ',' */
    if (key == NULL || arcx_path_validate_utf8_rfc3629((const uint8_t *)key, key_len) != 1) {
        return arcx_json_fail_sticky(
            writer, out_err, ARCX_ERR_INVALID_ARGUMENT, -49, "write_key", "Invalid NULL or non-UTF-8 key"
        );
    }

    if (top->has_elements != 0u) {
        if (arcx_json_emit_char(writer, ',', out_err) != ARCX_STATUS_OK) {
            return ARCX_STATUS_ERROR;
        }
    }
    if (arcx_json_emit_escaped_string(writer, key, key_len, out_err) != ARCX_STATUS_OK) {
        return ARCX_STATUS_ERROR;
    }
    if (arcx_json_emit_char(writer, ':', out_err) != ARCX_STATUS_OK) {
        return ARCX_STATUS_ERROR;
    }

    top->has_elements = 1u;
    top->expect_value = 1u;
    return ARCX_STATUS_OK;
}

arcx_result_status arcx_json_write_key(
    arcx_json_writer *writer,
    const char *key_cstr,
    arcx_error **out_err
) {
    if (key_cstr == NULL) {
        if (arcx_json_check_ready(writer, out_err, "write_key") != ARCX_STATUS_OK) {
            return ARCX_STATUS_ERROR;
        }
        return arcx_json_fail_sticky(
            writer, out_err, ARCX_ERR_INVALID_ARGUMENT, -49, "write_key", "NULL key string"
        );
    }
    return arcx_json_write_key_n(writer, key_cstr, strlen(key_cstr), out_err);
}

arcx_result_status arcx_json_write_null(arcx_json_writer *writer, arcx_error **out_err) {
    if (arcx_json_prepare_value_slot(writer, 0, out_err) != ARCX_STATUS_OK) {
        return ARCX_STATUS_ERROR;
    }
    return arcx_json_emit_bytes(writer, "null", 4u, out_err);
}

arcx_result_status arcx_json_write_bool(
    arcx_json_writer *writer,
    int value,
    arcx_error **out_err
) {
    if (arcx_json_prepare_value_slot(writer, 0, out_err) != ARCX_STATUS_OK) {
        return ARCX_STATUS_ERROR;
    }
    if (value != 0) {
        return arcx_json_emit_bytes(writer, "true", 4u, out_err);
    }
    return arcx_json_emit_bytes(writer, "false", 5u, out_err);
}

static arcx_result_status arcx_json_emit_uint64_digits(
    arcx_json_writer *writer,
    uint64_t mag,
    int is_neg,
    arcx_error **out_err
) {
    char rev[24];
    char out[25];
    size_t rlen = 0u;
    size_t olen = 0u;

    do {
        rev[rlen++] = (char)('0' + (unsigned)(mag % UINT64_C(10)));
        mag /= UINT64_C(10);
    } while (mag > 0u);

    if (is_neg != 0) {
        out[olen++] = '-';
    }
    while (rlen > 0u) {
        out[olen++] = rev[--rlen];
    }
    return arcx_json_emit_bytes(writer, out, olen, out_err);
}

arcx_result_status arcx_json_write_int64(
    arcx_json_writer *writer,
    int64_t value,
    arcx_error **out_err
) {
    if (arcx_json_prepare_value_slot(writer, 0, out_err) != ARCX_STATUS_OK) {
        return ARCX_STATUS_ERROR;
    }
    if (value < 0) {
        /* Overflow-safe magnitude for INT64_MIN */
        uint64_t mag = (uint64_t)(-(value + 1)) + UINT64_C(1);
        return arcx_json_emit_uint64_digits(writer, mag, 1, out_err);
    }
    return arcx_json_emit_uint64_digits(writer, (uint64_t)value, 0, out_err);
}

arcx_result_status arcx_json_write_uint64(
    arcx_json_writer *writer,
    uint64_t value,
    arcx_error **out_err
) {
    if (arcx_json_prepare_value_slot(writer, 0, out_err) != ARCX_STATUS_OK) {
        return ARCX_STATUS_ERROR;
    }
    return arcx_json_emit_uint64_digits(writer, value, 0, out_err);
}

arcx_result_status arcx_json_write_string_n(
    arcx_json_writer *writer,
    const char *str,
    size_t len,
    arcx_error **out_err
) {
    if (arcx_json_check_ready(writer, out_err, "write_string") != ARCX_STATUS_OK) {
        return ARCX_STATUS_ERROR;
    }
    /* Validate UTF-8 BEFORE mutating container comma/expect_value state */
    if (str == NULL || arcx_path_validate_utf8_rfc3629((const uint8_t *)str, len) != 1) {
        return arcx_json_fail_sticky(
            writer, out_err, ARCX_ERR_INVALID_ARGUMENT, -51, "write_string", "Invalid NULL or non-UTF-8 string"
        );
    }
    if (arcx_json_prepare_value_slot(writer, 0, out_err) != ARCX_STATUS_OK) {
        return ARCX_STATUS_ERROR;
    }
    return arcx_json_emit_escaped_string(writer, str, len, out_err);
}

arcx_result_status arcx_json_write_string(
    arcx_json_writer *writer,
    const char *str_cstr,
    arcx_error **out_err
) {
    if (str_cstr == NULL) {
        if (arcx_json_check_ready(writer, out_err, "write_string") != ARCX_STATUS_OK) {
            return ARCX_STATUS_ERROR;
        }
        return arcx_json_fail_sticky(
            writer, out_err, ARCX_ERR_INVALID_ARGUMENT, -50, "write_string", "NULL string pointer"
        );
    }
    return arcx_json_write_string_n(writer, str_cstr, strlen(str_cstr), out_err);
}

/* --------------------- JsonPath Serialization --------------------- */

static arcx_result_status arcx_json_emit_hex_string(
    arcx_json_writer *w,
    const uint8_t *bytes,
    size_t len,
    arcx_error **out_err
) {
    static const char k_hex[] = "0123456789abcdef";
    char chunk[128];

    if (arcx_json_emit_char(w, '"', out_err) != ARCX_STATUS_OK) {
        return ARCX_STATUS_ERROR;
    }
    size_t pos = 0u;
    while (pos < len) {
        size_t clen = 0u;
        while (pos < len && clen + 2u <= sizeof(chunk)) {
            uint8_t b = bytes[pos++];
            chunk[clen++] = k_hex[(b >> 4u) & 0x0Fu];
            chunk[clen++] = k_hex[b & 0x0Fu];
        }
        if (arcx_json_emit_bytes(w, chunk, clen, out_err) != ARCX_STATUS_OK) {
            return ARCX_STATUS_ERROR;
        }
    }
    return arcx_json_emit_char(w, '"', out_err);
}

static int arcx_json_validate_path_view_args(const arcx_path_view *view) {
    if (view == NULL || view->display_utf8 == NULL) {
        return 0;
    }
    if (arcx_path_validate_utf8_rfc3629(
            (const uint8_t *)view->display_utf8, strlen(view->display_utf8)) != 1) {
        return 0;
    }
    if (view->encoding == ARCX_PATH_ENC_UTF8) {
        if (view->raw_len > 0u && view->raw_bytes == NULL) {
            return 0;
        }
        if (view->raw_bytes != NULL &&
            arcx_path_validate_utf8_rfc3629(view->raw_bytes, view->raw_len) != 1) {
            return 0;
        }
        return 1;
    }
    if (view->encoding == ARCX_PATH_ENC_RAW_POSIX) {
        if (view->raw_bytes == NULL || view->raw_len == 0u) {
            return 0;
        }
        return 1;
    }
    return 0;
}

arcx_result_status arcx_json_write_path_view(
    arcx_json_writer *writer,
    const arcx_path_view *view,
    arcx_error **out_err
) {
    if (arcx_json_check_ready(writer, out_err, "write_path_view") != ARCX_STATUS_OK) {
        return ARCX_STATUS_ERROR;
    }
    if (!arcx_json_validate_path_view_args(view)) {
        return arcx_json_fail_sticky(
            writer, out_err, ARCX_ERR_INVALID_ARGUMENT, -60, "write_path_view", "Invalid arcx_path_view"
        );
    }

    if (arcx_json_begin_object(writer, out_err) != ARCX_STATUS_OK) {
        return ARCX_STATUS_ERROR;
    }
    if (arcx_json_write_key(writer, "display_utf8", out_err) != ARCX_STATUS_OK ||
        arcx_json_write_string(writer, view->display_utf8, out_err) != ARCX_STATUS_OK) {
        return ARCX_STATUS_ERROR;
    }
    const char *enc_str = (view->encoding == ARCX_PATH_ENC_UTF8) ? "UTF8" : "RAW_POSIX";
    if (arcx_json_write_key(writer, "encoding", out_err) != ARCX_STATUS_OK ||
        arcx_json_write_string(writer, enc_str, out_err) != ARCX_STATUS_OK) {
        return ARCX_STATUS_ERROR;
    }
    if (arcx_json_write_key(writer, "raw_hex", out_err) != ARCX_STATUS_OK) {
        return ARCX_STATUS_ERROR;
    }
    if (view->encoding == ARCX_PATH_ENC_RAW_POSIX) {
        if (arcx_json_prepare_value_slot(writer, 0, out_err) != ARCX_STATUS_OK) {
            return ARCX_STATUS_ERROR;
        }
        if (arcx_json_emit_hex_string(writer, view->raw_bytes, view->raw_len, out_err) != ARCX_STATUS_OK) {
            return ARCX_STATUS_ERROR;
        }
    } else {
        if (arcx_json_write_null(writer, out_err) != ARCX_STATUS_OK) {
            return ARCX_STATUS_ERROR;
        }
    }
    return arcx_json_end_object(writer, out_err);
}

/* --------------------- Unified Envelope Helpers --------------------- */

static arcx_result_status arcx_json_write_nullable_cstr(
    arcx_json_writer *writer,
    const char *s,
    arcx_error **out_err
) {
    if (s == NULL) {
        return arcx_json_write_null(writer, out_err);
    }
    return arcx_json_write_string(writer, s, out_err);
}

static arcx_result_status arcx_json_write_nullable_path(
    arcx_json_writer *writer,
    const arcx_path_view *path,
    arcx_error **out_err
) {
    if (path == NULL) {
        return arcx_json_write_null(writer, out_err);
    }
    return arcx_json_write_path_view(writer, path, out_err);
}

arcx_result_status arcx_json_write_warning_item(
    arcx_json_writer *writer,
    const arcx_json_warning_item *item,
    arcx_error **out_err
) {
    if (arcx_json_check_ready(writer, out_err, "write_warning") != ARCX_STATUS_OK) {
        return ARCX_STATUS_ERROR;
    }
    if (item == NULL || item->code == NULL || item->message == NULL) {
        return arcx_json_fail_sticky(
            writer, out_err, ARCX_ERR_INVALID_ARGUMENT, -70, "write_warning", "Invalid warning item"
        );
    }
    if (arcx_json_begin_object(writer, out_err) != ARCX_STATUS_OK) {
        return ARCX_STATUS_ERROR;
    }
    if (arcx_json_write_key(writer, "code", out_err) != ARCX_STATUS_OK ||
        arcx_json_write_string(writer, item->code, out_err) != ARCX_STATUS_OK ||
        arcx_json_write_key(writer, "message", out_err) != ARCX_STATUS_OK ||
        arcx_json_write_string(writer, item->message, out_err) != ARCX_STATUS_OK ||
        arcx_json_write_key(writer, "path", out_err) != ARCX_STATUS_OK ||
        arcx_json_write_nullable_path(writer, item->path, out_err) != ARCX_STATUS_OK) {
        return ARCX_STATUS_ERROR;
    }
    return arcx_json_end_object(writer, out_err);
}

arcx_result_status arcx_json_write_error_item(
    arcx_json_writer *writer,
    const arcx_json_error_item *item,
    arcx_error **out_err
) {
    if (arcx_json_check_ready(writer, out_err, "write_error") != ARCX_STATUS_OK) {
        return ARCX_STATUS_ERROR;
    }
    if (item == NULL) {
        return arcx_json_fail_sticky(
            writer, out_err, ARCX_ERR_INVALID_ARGUMENT, -71, "write_error", "NULL error item"
        );
    }

    const char *cat = item->category_override;
    if (cat == NULL) {
        if (item->err != NULL) {
            cat = arcx_error_category_name(arcx_error_get_category(item->err));
        } else {
            cat = "INTERNAL";
        }
    }
    const char *msg = item->message_override;
    if (msg == NULL) {
        msg = (item->err != NULL) ? arcx_error_get_message(item->err) : "";
    }
    const char *stage = item->stage_override;
    if (stage == NULL) {
        stage = (item->err != NULL) ? arcx_error_get_stage(item->err) : "";
    }
    int64_t os_code = (item->err != NULL && item->os_code == 0)
        ? arcx_error_get_os_code(item->err)
        : item->os_code;

    if (arcx_json_begin_object(writer, out_err) != ARCX_STATUS_OK) {
        return ARCX_STATUS_ERROR;
    }
    if (arcx_json_write_key(writer, "category", out_err) != ARCX_STATUS_OK ||
        arcx_json_write_string(writer, cat, out_err) != ARCX_STATUS_OK ||
        arcx_json_write_key(writer, "code", out_err) != ARCX_STATUS_OK) {
        return ARCX_STATUS_ERROR;
    }
    if (item->code_str != NULL) {
        if (arcx_json_write_string(writer, item->code_str, out_err) != ARCX_STATUS_OK) {
            return ARCX_STATUS_ERROR;
        }
    } else if (item->err != NULL) {
        if (arcx_json_write_int64(writer, (int64_t)arcx_error_get_code(item->err), out_err) != ARCX_STATUS_OK) {
            return ARCX_STATUS_ERROR;
        }
    } else {
        if (arcx_json_write_int64(writer, 0, out_err) != ARCX_STATUS_OK) {
            return ARCX_STATUS_ERROR;
        }
    }
    if (arcx_json_write_key(writer, "message", out_err) != ARCX_STATUS_OK ||
        arcx_json_write_string(writer, msg, out_err) != ARCX_STATUS_OK ||
        arcx_json_write_key(writer, "stage", out_err) != ARCX_STATUS_OK ||
        arcx_json_write_string(writer, stage, out_err) != ARCX_STATUS_OK ||
        arcx_json_write_key(writer, "backend_id", out_err) != ARCX_STATUS_OK ||
        arcx_json_write_nullable_cstr(writer, item->backend_id, out_err) != ARCX_STATUS_OK ||
        arcx_json_write_key(writer, "format_id", out_err) != ARCX_STATUS_OK ||
        arcx_json_write_nullable_cstr(writer, item->format_id, out_err) != ARCX_STATUS_OK ||
        arcx_json_write_key(writer, "os_code", out_err) != ARCX_STATUS_OK ||
        arcx_json_write_int64(writer, os_code, out_err) != ARCX_STATUS_OK ||
        arcx_json_write_key(writer, "path", out_err) != ARCX_STATUS_OK ||
        arcx_json_write_nullable_path(writer, item->path, out_err) != ARCX_STATUS_OK) {
        return ARCX_STATUS_ERROR;
    }
    return arcx_json_end_object(writer, out_err);
}

arcx_result_status arcx_json_envelope_begin_data(
    arcx_json_writer *writer,
    const char *command,
    arcx_result_status status,
    int32_t exit_code,
    arcx_error **out_err
) {
    if (arcx_json_check_ready(writer, out_err, "envelope_begin") != ARCX_STATUS_OK) {
        return ARCX_STATUS_ERROR;
    }
    const char *status_name = arcx_result_status_name(status);
    if (writer->depth != 0u || writer->doc_state != ARCX_JSON_DOC_INITIAL ||
        writer->envelope_active != 0u ||
        command == NULL || command[0] == '\0' || strcmp(status_name, "UNKNOWN") == 0) {
        return arcx_json_fail_sticky(
            writer, out_err, ARCX_ERR_INVALID_ARGUMENT, -72, "envelope_begin", "Invalid envelope parameters"
        );
    }

    if (arcx_json_begin_object(writer, out_err) != ARCX_STATUS_OK) {
        return ARCX_STATUS_ERROR;
    }
    if (arcx_json_write_key(writer, "schema_version", out_err) != ARCX_STATUS_OK ||
        arcx_json_write_int64(writer, ARCX_JSON_SCHEMA_VERSION, out_err) != ARCX_STATUS_OK ||
        arcx_json_write_key(writer, "arcx_version", out_err) != ARCX_STATUS_OK ||
        arcx_json_write_string(writer, arcx_version_string(), out_err) != ARCX_STATUS_OK ||
        arcx_json_write_key(writer, "command", out_err) != ARCX_STATUS_OK ||
        arcx_json_write_string(writer, command, out_err) != ARCX_STATUS_OK ||
        arcx_json_write_key(writer, "status", out_err) != ARCX_STATUS_OK ||
        arcx_json_write_string(writer, status_name, out_err) != ARCX_STATUS_OK ||
        arcx_json_write_key(writer, "exit_code", out_err) != ARCX_STATUS_OK ||
        arcx_json_write_int64(writer, (int64_t)exit_code, out_err) != ARCX_STATUS_OK ||
        arcx_json_write_key(writer, "data", out_err) != ARCX_STATUS_OK ||
        arcx_json_begin_object(writer, out_err) != ARCX_STATUS_OK) {
        return ARCX_STATUS_ERROR;
    }
    writer->envelope_active = 1u;
    writer->envelope_ending = 0u;
    writer->envelope_ended = 0u;
    writer->envelope_corrupted = 0u;
    return ARCX_STATUS_OK;
}

arcx_result_status arcx_json_envelope_end(
    arcx_json_writer *writer,
    const arcx_json_warning_item *warnings,
    size_t warning_count,
    const arcx_json_error_item *errors,
    size_t error_count,
    arcx_error **out_err
) {
    if (arcx_json_check_ready(writer, out_err, "envelope_end") != ARCX_STATUS_OK) {
        return ARCX_STATUS_ERROR;
    }
    if ((warning_count > 0u && warnings == NULL) || (error_count > 0u && errors == NULL)) {
        return arcx_json_fail_sticky(
            writer, out_err, ARCX_ERR_INVALID_ARGUMENT, -73, "envelope_end", "NULL warnings/errors array with non-zero count"
        );
    }
    if (writer->envelope_active == 0u ||
        writer->envelope_ended != 0u ||
        writer->envelope_corrupted != 0u ||
        writer->doc_state != ARCX_JSON_DOC_IN_CONTAINER ||
        writer->depth != 2u ||
        writer->frames[0].kind != ARCX_JSON_CONTAINER_OBJECT ||
        writer->frames[1].kind != ARCX_JSON_CONTAINER_OBJECT ||
        writer->frames[0].expect_value != 0u ||
        writer->frames[1].expect_value != 0u) {
        return arcx_json_fail_sticky(
            writer,
            out_err,
            ARCX_ERR_INVALID_ARGUMENT,
            -74,
            "envelope_end",
            "Envelope state invalid for envelope_end()"
        );
    }

    writer->envelope_ended = 1u;
    writer->envelope_ending = 1u;

    /* Close `data` object */
    if (arcx_json_end_object(writer, out_err) != ARCX_STATUS_OK) {
        writer->envelope_ending = 0u;
        return ARCX_STATUS_ERROR;
    }

    if (arcx_json_write_key(writer, "warnings", out_err) != ARCX_STATUS_OK ||
        arcx_json_begin_array(writer, out_err) != ARCX_STATUS_OK) {
        writer->envelope_ending = 0u;
        return ARCX_STATUS_ERROR;
    }
    for (size_t i = 0u; i < warning_count; ++i) {
        if (arcx_json_write_warning_item(writer, &warnings[i], out_err) != ARCX_STATUS_OK) {
            writer->envelope_ending = 0u;
            return ARCX_STATUS_ERROR;
        }
    }
    if (arcx_json_end_array(writer, out_err) != ARCX_STATUS_OK) {
        writer->envelope_ending = 0u;
        return ARCX_STATUS_ERROR;
    }

    if (arcx_json_write_key(writer, "errors", out_err) != ARCX_STATUS_OK ||
        arcx_json_begin_array(writer, out_err) != ARCX_STATUS_OK) {
        writer->envelope_ending = 0u;
        return ARCX_STATUS_ERROR;
    }
    for (size_t i = 0u; i < error_count; ++i) {
        if (arcx_json_write_error_item(writer, &errors[i], out_err) != ARCX_STATUS_OK) {
            writer->envelope_ending = 0u;
            return ARCX_STATUS_ERROR;
        }
    }
    if (arcx_json_end_array(writer, out_err) != ARCX_STATUS_OK) {
        writer->envelope_ending = 0u;
        return ARCX_STATUS_ERROR;
    }

    if (arcx_json_end_object(writer, out_err) != ARCX_STATUS_OK) {
        writer->envelope_ending = 0u;
        return ARCX_STATUS_ERROR;
    }
    writer->envelope_ending = 0u;
    writer->envelope_active = 0u;
    return arcx_json_writer_finish(writer, out_err);
}
