# ARCX P1-05 Completion Report — Zero-Dependency Streaming JSON Writer

**Date:** 2026-12-16
**Branch:** `phase1-p1-02b-path-engine`
**Predecessor Baseline:** `841076f1776762098cac0eec9fe06c48706d8683` (`P1-03-02-COND-CLOSE`, preceded by CI Run `49774837465` 8/8 PASS)
**Status:** `IMPLEMENTED / LINUX_VERIFIED_CI_PENDING` (Linux GCC + Clang 23.1.7 + ASan/UBSan + TSan + Python strict parser + ELF 30/30 + Consumers verified locally; Windows MSVC/Clang awaiting GitHub Actions CI run on push)

---

## 1. Executive Summary & Architectural Boundaries

P1-05 implements an internal, zero-third-party-dependency, strict RFC 8259 streaming JSON writer inside `libarcx`:

- **Source Files Added:**
  - `src/libarcx/core/json_writer.h`
  - `src/libarcx/core/json_writer.c`
- **Tests & Verification Tools Added / Updated:**
  - `tests/unit/test_json_writer.c` (registered in `CMakeLists.txt` as `P1_05_JsonWriter`)
  - `scripts/verify_p1_05_json.py` (independent Python `json.loads()` verification script)
  - `.github/workflows/ci.yml` (runs `verify_p1_05_json.py` in `linux` & `windows` CI jobs and guards against `arcx_json_` export leaks)
- **Strict Redlines Verified Preserved:**
  - `ARCX_API_FROZEN == 0` (unchanged)
  - `include/arcx/` untouched; zero new public headers
  - `src/libarcx/libarcx.map` untouched; ELF exports verified at exact **30/30** public symbols (`0` `arcx_json_*` or `utf8proc_*` leaks)
  - Zero third-party JSON library dependencies
  - No `include/arcx/capability.h`, `src/libarcx/backend/`, `src/libarcx/capability/`, Backend Manager C code, or `doctor`/`backends`/`formats` CLI commands created
  - P1-02B Path Engine public behavior untouched

---

## 2. Implementation Architecture

### 2.1 Explicit Container State Machine
- Maintains `arcx_json_doc_state` (`INITIAL` -> `IN_CONTAINER` -> `COMPLETE`, or sticky terminal `ERROR`).
- Stack entries (`arcx_json_frame`) track container kind (`OBJECT` / `ARRAY`), `has_elements`, and `expect_value`.
- Automatically manages `,` separators and `:` after keys.
- Prevents unmatched `end_object()` / `end_array()`, keys outside objects, values where keys are expected, dangling keys at `end_object()`, incomplete root containers at `finish()`, and duplicate root documents without explicit `arcx_json_writer_reset()`.
- Maximum container depth defaults to `ARCX_JSON_DEFAULT_MAX_DEPTH` (`64`), bounded by `ARCX_JSON_HARD_MAX_DEPTH` (`256`) with static overflow guard on frame allocation.
- Sticky terminal error state halts all subsequent writes and flushes without further sink calls.

### 2.2 Sink Abstraction & Bounded Buffer
- Callback sink (`arcx_json_sink_write_fn`) uses a `256`-byte internal staging buffer (`stage`) with overflow-checked appends (`len <= sizeof(w->stage) - w->stage_len`).
- Handles partial/short writes (`0 < written < rem`) by looping until all staged bytes are committed.
- Fails closed on callback error, zero-progress stall (`written == 0`), or byte-count overrun (`written > rem`).
- Bounded memory buffer (`arcx_json_buffer`) initializes with configurable initial capacity and strict `max_capacity` (default `ARCX_JSON_DEFAULT_MAX_BUF = 16 MiB`), overflow-safe geometric growth, and test-only allocator fault-injection hooks (`arcx_json_alloc_hooks` / `arcx_json_set_alloc_hooks_for_test`).

### 2.3 RFC 8259 Escaping & RFC-3629 UTF-8 Reuse
- Directly reuses P1-02B's `arcx_path_validate_utf8_rfc3629()` from `src/libarcx/path/path_internal.h` (zero duplicate UTF-8 decoder), rejecting isolated surrogates, overlong encodings, `> U+10FFFF`, truncated sequences, isolated continuation bytes, and invalid lead bytes (`0x80..0xC1`, `>= 0xF5`).
- String and key emission accepts explicit lengths (supporting embedded NUL bytes `'a\0b'`).
- Escapes `"`, `\`, `\b`, `\f`, `\n`, `\r`, `\t`, and every control byte `0x00..0x1F` using lowercase `\u00xx`.
- Integer formatting (`int64_t` including `INT64_MIN`, `uint64_t`) uses deterministic stack formatting without `sprintf`.

### 2.4 `JsonPath` Serialization & CLI Envelope Helpers
- `arcx_json_write_path_view()` emits `display_utf8`, `encoding`, and `raw_hex` aligned with `docs/06-interface/JSON_OUTPUT_SPEC.md`:
  - `ARCX_PATH_ENC_UTF8`: validates `display_utf8` as RFC-3629 UTF-8 and sets `raw_hex: null`; rejects spoofed invalid-UTF-8 inputs tagged as `UTF8`.
  - `ARCX_PATH_ENC_RAW_POSIX`: converts non-UTF-8 `raw_bytes` into lowercase `raw_hex` chunks and validates `display_utf8`.
- `arcx_json_envelope_begin_data()`, `arcx_json_envelope_end()`, `arcx_json_write_warning_item()`, and `arcx_json_write_error_item()` emit the unified CLI JSON envelope (`schema_version`, `arcx_version`, `command`, `status`, `exit_code`, `data`, `warnings`, `errors`).

---

## 3. Test Coverage & Verification Evidence

### 3.1 Unit Test Matrix (`tests/unit/test_json_writer.c`)
Covers 20+ core cases plus CLI envelope and `--emit-fixtures` mode:
1. Empty string & nested `"` / `\` escaping.
2. Explicit-length embedded NUL (`"abc\0def"`).
3. All control bytes `0x00..0x1F` escaped cleanly as `\u00xx`.
4. Pre-escaped literals preserved without double-escaping ambiguity.
5. Multi-byte CJK (`"中文测试"`) & 4-byte Emoji (`"📦🔒🚀"`).
6. Integer boundaries (`0`, `-1`, `INT64_MIN`, `INT64_MAX`, `UINT64_MAX`) & booleans/null.
7. Invalid UTF-8: isolated lead/continuation byte & `0xFF`.
8. Invalid UTF-8: truncated multi-byte sequence.
9. Invalid UTF-8: UTF-16 surrogates (`U+D800..U+DFFF`) & overlong sequences (`0xC0 0xAF`).
10. Invalid UTF-8: out-of-range scalar (`> U+10FFFF`) in key or string value.
11. Structural errors: value instead of key in object, key without value at `end_object()`.
12. Structural errors: mismatched `end_object()` / `end_array()` & `finish()` with unclosed container.
13. Depth limit enforcement & sticky terminal `ARCX_JSON_DOC_ERROR` blocking subsequent writes.
14. Multiple root documents rejected unless explicit `arcx_json_writer_reset()`.
15. Callback sink short-write loop (1 byte per call + partial chunks).
16. Callback sink error propagation & sticky halt of subsequent callbacks.
17. Callback sink 0-progress (`written == 0`) & overrun (`written > len`) fail-closed rejection.
18. Bounded buffer overflow (`max_capacity`) & allocator OOM fault injection with leak-free cleanup.
19. `JsonPath` serialization (`ARCX_PATH_ENC_RAW_POSIX` -> lowercase `raw_hex`, `ARCX_PATH_ENC_UTF8` -> `raw_hex: null`, spoofed view rejected).
20. Unified CLI envelope roundtrip (`warnings` + chained `errors` + `reset()`).

### 3.2 Executed Checks (2026-12-16)
| Toolchain / Check | Scope | Result | Notes |
|---|---|---|---|
| **Linux GCC 16.2.1** (`PORTABLE`, `-Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror`) | Build + CTest `12/12` + `verify_p1_05_json.py` | **PASS** (`12/12`) | Includes `P1_01A`, `P1_02A`, `P1_02B` non-regression, `P1_05_JsonWriter`, Python `json.loads()` strict parse |
| **Linux GCC 16.2.1 ELF & Consumers** | `nm -D libarcx.so` + `find_package(arcx)` C11/C++17 default/shared/static | **PASS** (`30/30` symbols, `6/6` consumers) | `0` `arcx_json_` or `utf8proc_` symbol leaks |
| **Linux Clang 23.1.7** (`PORTABLE`, strict warnings) | Build + CTest `12/12` + `verify_p1_05_json.py` + `nm -D` | **PASS** (`12/12`, `30/30` symbols) | Independent strict `json.loads()` roundtrip verified |
| **Linux Clang 23.1.7 `ASAN_UBSAN`** (`ASAN_OPTIONS=detect_leaks=1`) | Build + CTest `12/12` | **PASS** (`12/12`, zero leaks/UB) | Verified OOM & error paths free all internal memory |
| **Linux Clang 23.1.7 `TSAN`** (Zero suppression) | Build + CTest `12/12` | **PASS** (`12/12`) | Zero data-race warnings |
| **Windows MSVC / LLVM Clang 23.1.7 (CI)** | Pending push to `origin/phase1-p1-02b-path-engine` | **PENDING_CI** | `test_json_writer.c` proactively handles MSVC `fopen_s` under `/W4 /WX` |

---

## 4. Open Issues & Next Boundaries
- Existing open items (`OPEN-01`–`OPEN-04`) remain unchanged; `OPEN-CI-01` remains `CLOSED / RESOLVED`.
- `P1-04` (`doctor` / `backends` / `formats` CLI) and `Backend Manager` C implementation remain strictly **NOT STARTED**, awaiting formal external API approval of `P1-03-02` (`P1_03_02_API_APPROVAL.md`).
