#ifndef ARCX_JSON_WRITER_INTERNAL_H
#define ARCX_JSON_WRITER_INTERNAL_H

/*
 * Internal P1-05 Zero-Dependency Streaming JSON Writer.
 * Strict RFC 8259 escaping, RFC 3629 UTF-8 validation (reusing P1-02B path validator),
 * bounded container nesting, sink short-write/sticky-error handling, JsonPath
 * lossless raw_hex encoding, and unified CLI envelope helpers.
 *
 * NEVER exposed in include/arcx/ or shared-library export tables.
 */

#include "arcx/error.h"
#include "arcx/types.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ARCX_JSON_DEFAULT_MAX_DEPTH 64u
#define ARCX_JSON_HARD_MAX_DEPTH    256u
#define ARCX_JSON_DEFAULT_MAX_BUF   (UINT64_C(16) * UINT64_C(1024) * UINT64_C(1024))
#define ARCX_JSON_SCHEMA_VERSION    1

typedef struct arcx_json_writer arcx_json_writer;

typedef enum arcx_json_doc_state {
    ARCX_JSON_DOC_INITIAL = 0,
    ARCX_JSON_DOC_IN_CONTAINER = 1,
    ARCX_JSON_DOC_COMPLETE = 2,
    ARCX_JSON_DOC_ERROR = 3
} arcx_json_doc_state;

typedef enum arcx_json_container_kind {
    ARCX_JSON_CONTAINER_OBJECT = 1,
    ARCX_JSON_CONTAINER_ARRAY = 2
} arcx_json_container_kind;

/*
 * Streaming sink write callback.
 * - Must return ARCX_STATUS_OK and set `*out_written` in `[1..len]` on progress
 *   (short writes `< len` are retried in a bounded progress loop).
 * - Returning `*out_written == 0`, `*out_written > len`, or non-OK status fails closed
 *   into sticky error state and never calls the callback again.
 */
typedef arcx_result_status (*arcx_json_sink_write_fn)(
    const void *data,
    size_t len,
    size_t *out_written,
    void *user_data
);

/* Optional internal white-box allocator hooks for OOM fault injection tests */
typedef struct arcx_json_alloc_hooks {
    void *(*alloc_fn)(size_t size, void *user_data);
    void *(*realloc_fn)(void *ptr, size_t new_size, void *user_data);
    void (*free_fn)(void *ptr, void *user_data);
    void *user_data;
} arcx_json_alloc_hooks;

void arcx_json_set_alloc_hooks_for_test(const arcx_json_alloc_hooks *hooks);

/*
 * Bounded growable UTF-8 memory buffer sink (alternative or target behind callback).
 * - `data` stays NUL-terminated when non-NULL (`data[len] == '\0'`).
 * - Growth strictly checks integer overflow and caps at `max_capacity` bytes
 *   (excluding the trailing NUL byte, or total allocation <= max_capacity + 1).
 */
typedef struct arcx_json_buffer {
    char *data;
    size_t len;
    size_t capacity;
    size_t max_capacity;
} arcx_json_buffer;

arcx_result_status arcx_json_buffer_init(
    arcx_json_buffer *buf,
    size_t initial_capacity,
    size_t max_capacity,
    arcx_error **out_err
);
void arcx_json_buffer_destroy(arcx_json_buffer *buf);
void arcx_json_buffer_clear(arcx_json_buffer *buf);

/*
 * Writer lifecycle & reset contract:
 * - `max_depth == 0` selects ARCX_JSON_DEFAULT_MAX_DEPTH (64);
 *   values > ARCX_JSON_HARD_MAX_DEPTH (256) are rejected.
 * - Multi-document rule: a second root document on the same writer is rejected
 *   unless caller explicitly calls `arcx_json_writer_reset()` (when permitted).
 * - Sticky sink failure (`sink_failed`): ANY sink callback error, zero-progress
 *   stall, overrun violation, or buffer sink capacity/OOM failure marks the writer
 *   with a permanent `sink_failed` flag. `arcx_json_writer_reset()` CANNOT clear
 *   `sink_failed` and refuses to restore the writer; only destroy + recreate recovers.
 * - Callback writer reset rule:
 *   * Before any byte has been emitted to the sink callback (`has_emitted_bytes == 0`,
 *     e.g. only internal staging data exists and `!sink_failed`), `reset()` safely
 *     discards staged bytes and restores `INITIAL` without invoking the callback.
 *   * Once ANY byte has been committed to the callback sink (`has_emitted_bytes != 0`),
 *     `reset()` is rejected (transitions to `ERROR`) because external streams lack a
 *     framing/rollback protocol and cannot un-emit written bytes.
 *
 * Buffer preconditions & ownership contract for `arcx_json_writer_create_buffer()`:
 * - Required initial buffer invariants (non-empty/dirty/inconsistent buffers are rejected
 *   with `ARCX_ERR_INVALID_ARGUMENT` without modifying any field or byte of `buf`, and
 *   leaving `*out_writer == NULL`):
 *   * `buf != NULL`, `buf->max_capacity > 0`, `buf->max_capacity <= SIZE_MAX - 1`
 *   * `buf->len == 0` (must be empty; caller must clear or create a fresh buffer)
 *   * `buf->len <= buf->capacity <= buf->max_capacity`
 *   * if `buf->capacity == 0`, `buf->data == NULL` (zero-initial-capacity init is valid)
 *   * if `buf->capacity > 0`, `buf->data != NULL` and `buf->data[0] == '\0'`
 * - Non-owning borrow: The writer does NOT take ownership of `buf`.
 * - Lifetime: `buf` MUST remain valid at a fixed memory address from
 *   `arcx_json_writer_create_buffer()` until AFTER `arcx_json_writer_destroy()` returns.
 * - Interleaved access: Caller MUST NOT call `arcx_json_buffer_clear()`,
 *   `arcx_json_buffer_destroy()`, or mutate `buf->data` / `buf->len` while the
 *   writer is active (read-only inspection after `finish()` or `destroy()` is safe).
 * - Destruction: `arcx_json_writer_destroy()` NEVER clears or frees `buf`; the caller
 *   must call `arcx_json_buffer_destroy(buf)` separately after destroying the writer.
 */
arcx_result_status arcx_json_writer_create_callback(
    arcx_json_sink_write_fn write_fn,
    void *user_data,
    uint32_t max_depth,
    arcx_json_writer **out_writer,
    arcx_error **out_err
);

arcx_result_status arcx_json_writer_create_buffer(
    arcx_json_buffer *buf,
    uint32_t max_depth,
    arcx_json_writer **out_writer,
    arcx_error **out_err
);

void arcx_json_writer_destroy(arcx_json_writer *writer);

/*
 * Explicitly resets writer state:
 * - Rejected if `sink_failed != 0` (sink errors are permanent).
 * - For buffer writers (`sink_failed == 0`): clears the attached buffer via
 *   `arcx_json_buffer_clear()` and resets to `INITIAL` for a fresh document.
 * - For callback writers (`sink_failed == 0`): succeeds ONLY if `has_emitted_bytes == 0`
 *   (discards un-flushed staging bytes); rejected with `ERROR` once any byte has
 *   been committed to the callback sink.
 */
arcx_result_status arcx_json_writer_reset(
    arcx_json_writer *writer,
    arcx_error **out_err
);

/*
 * Flushes remaining staged bytes to sink and verifies doc is COMPLETE (depth == 0).
 * - Repeated calls to `finish()` after an already-succeeded `finish()` (with no
 *   intervening reset or error) act as an explicit idempotent no-op returning
 *   ARCX_STATUS_OK without invoking the sink callback or emitting bytes.
 * - Fails if the writer is in ERROR/`sink_failed`, INITIAL (empty), or IN_CONTAINER.
 */
arcx_result_status arcx_json_writer_finish(
    arcx_json_writer *writer,
    arcx_error **out_err
);

arcx_json_doc_state arcx_json_writer_get_state(const arcx_json_writer *writer);
uint32_t arcx_json_writer_get_depth(const arcx_json_writer *writer);
int arcx_json_writer_has_error(const arcx_json_writer *writer);

/* Containers */
arcx_result_status arcx_json_begin_object(arcx_json_writer *writer, arcx_error **out_err);
arcx_result_status arcx_json_end_object(arcx_json_writer *writer, arcx_error **out_err);
arcx_result_status arcx_json_begin_array(arcx_json_writer *writer, arcx_error **out_err);
arcx_result_status arcx_json_end_array(arcx_json_writer *writer, arcx_error **out_err);

/* Object keys (strict UTF-8 + RFC 8259 escaping, explicit length) */
arcx_result_status arcx_json_write_key_n(
    arcx_json_writer *writer,
    const char *key,
    size_t key_len,
    arcx_error **out_err
);
arcx_result_status arcx_json_write_key(
    arcx_json_writer *writer,
    const char *key_cstr,
    arcx_error **out_err
);

/* Values */
arcx_result_status arcx_json_write_null(arcx_json_writer *writer, arcx_error **out_err);
arcx_result_status arcx_json_write_bool(
    arcx_json_writer *writer,
    int value,
    arcx_error **out_err
);
arcx_result_status arcx_json_write_int64(
    arcx_json_writer *writer,
    int64_t value,
    arcx_error **out_err
);
arcx_result_status arcx_json_write_uint64(
    arcx_json_writer *writer,
    uint64_t value,
    arcx_error **out_err
);
arcx_result_status arcx_json_write_string_n(
    arcx_json_writer *writer,
    const char *str,
    size_t len,
    arcx_error **out_err
);
arcx_result_status arcx_json_write_string(
    arcx_json_writer *writer,
    const char *str_cstr,
    arcx_error **out_err
);

/*
 * JsonPath serialization (JSON_OUTPUT_SPEC.md §3):
 * Writes `{ "display_utf8": ..., "encoding": "UTF8"|"RAW_POSIX", "raw_hex": null|"<hex>" }`.
 * - Rejects NULL `view`, unknown `encoding`, NULL `display_utf8`, invalid UTF-8 in
 *   `display_utf8`, or UTF8-labeled `raw_bytes` containing non-UTF-8 bytes.
 * - For RAW_POSIX, encodes `view->raw_bytes[0..raw_len)` losslessly as lowercase hex.
 */
arcx_result_status arcx_json_write_path_view(
    arcx_json_writer *writer,
    const arcx_path_view *view,
    arcx_error **out_err
);

/*
 * Unified CLI Envelope helpers (JSON_OUTPUT_SPEC.md §2):
 *   { schema_version, arcx_version, command, status, exit_code, data, warnings, errors }
 */
typedef struct arcx_json_warning_item {
    const char *code;
    const char *message;
    const arcx_path_view *path; /* optional, NULL emits null */
} arcx_json_warning_item;

typedef struct arcx_json_error_item {
    const arcx_error *err;      /* optional structured error */
    const char *category_override;
    const char *code_str;       /* e.g. "ERR_PATH_TRAVERSAL"; if NULL, formats err numeric code */
    const char *message_override;
    const char *stage_override;
    const char *backend_id;     /* optional, NULL emits null */
    const char *format_id;      /* optional, NULL emits null */
    int64_t os_code;
    const arcx_path_view *path; /* optional, NULL emits null */
} arcx_json_error_item;

arcx_result_status arcx_json_write_warning_item(
    arcx_json_writer *writer,
    const arcx_json_warning_item *item,
    arcx_error **out_err
);

arcx_result_status arcx_json_write_error_item(
    arcx_json_writer *writer,
    const arcx_json_error_item *item,
    arcx_error **out_err
);

/*
 * Streaming envelope helper:
 * 1. `arcx_json_envelope_begin_data()` opens root `{`, emits `schema_version`,
 *    `arcx_version`, `command`, `status`, `exit_code`, writes key `"data"` and opens `{`.
 * 2. Caller streams command-specific fields inside `data`.
 * 3. `arcx_json_envelope_end()` closes `data` `}`, emits `"warnings": [...]` &
 *    `"errors": [...]`, closes root `}`, and calls `arcx_json_writer_finish()`.
 */
arcx_result_status arcx_json_envelope_begin_data(
    arcx_json_writer *writer,
    const char *command,
    arcx_result_status status,
    int32_t exit_code,
    arcx_error **out_err
);

arcx_result_status arcx_json_envelope_end(
    arcx_json_writer *writer,
    const arcx_json_warning_item *warnings,
    size_t warning_count,
    const arcx_json_error_item *errors,
    size_t error_count,
    arcx_error **out_err
);

#ifdef __cplusplus
}
#endif

#endif /* ARCX_JSON_WRITER_INTERNAL_H */
