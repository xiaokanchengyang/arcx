# ARCX P1-05 Completion Report — Zero-Dependency Streaming JSON Writer (Final Closure)

**Date:** 2026-12-17
**Branch:** `phase1-p1-02b-path-engine`
**Final Source Commit SHA:** `c5e8cb7a0d02cfc0ceecfcdbff07bd04371766bc`
**Verified Source CI Run:** [`49996390293`](https://github.com/xiaokanchengyang/arcx/actions/runs/49996390293) (`8/8` Jobs `WORKFLOW_RUN_CONCLUSION_SUCCESS`)
**Historical P1-05 Baselines:**
- `dab656fd99f6daa53c228b950170841a1427abef` ([Run `49778166120`](https://github.com/xiaokanchengyang/arcx/actions/runs/49778166120) `8/8 PASS`) — initial streaming JSON writer
- `7def62fbf7b010a64c6dc41489d1edb3e6dcdd8f` ([Run `49990549587`](https://github.com/xiaokanchengyang/arcx/actions/runs/49990549587) `8/8 PASS`) — `sink_failed`, callback vs buffer reset, RFC 8259 constants, envelope guard
- `c5e8cb7a0d02cfc0ceecfcdbff07bd04371766bc` ([Run `49996390293`](https://github.com/xiaokanchengyang/arcx/actions/runs/49996390293) `8/8 PASS`) — `arcx_json_writer_create_buffer()` empty & invariant preconditions + `B1`–`B10`

**Status:** **`READY_FOR_INDEPENDENT_REVIEW`**

---

## 1. Summary of Defects Resolved Across P1-05 Closure

1. **Buffer Writer Creation Preconditions (`c5e8cb7a`):**
   - Added `arcx_json_buffer_validate_fresh()` inside `src/libarcx/core/json_writer.c` called at the top of `arcx_json_writer_create_buffer()`.
   - Enforces `buf != NULL`, `max_capacity > 0 && max_capacity <= SIZE_MAX - 1`, `len == 0`, `len <= capacity <= max_capacity`, `capacity == 0 => data == NULL` (preserving valid 0-initial-capacity init), and `capacity > 0 => data != NULL && data[0] == '\0'`.
   - Rejects invalid, non-empty, or dirty buffers with `ARCX_STATUS_ERROR` (`ARCX_ERR_INVALID_ARGUMENT`), `*out_writer == NULL`, zero buffer mutation, and zero memory leaks.
2. **Lifecycle & Sticky Error Guarantees (`7def62f`):**
   - Dedicated permanent `sink_failed` flag never cleared by `arcx_json_writer_reset()`; sink callbacks are never re-invoked once failed.
   - `has_emitted_bytes` commit tracking distinguishes Callback vs Buffer `reset()`: Callback writers can safely discard un-flushed staging bytes before any sink emission, but reject `reset()` once any byte is committed externally; Buffer writers clear their borrowed buffer on `reset()` when `!sink_failed`.
   - Explicit idempotent repeated `arcx_json_writer_finish()` semantics (`0` extra sink calls when already `COMPLETE`, errors on incomplete/error states).
   - Non-owning buffer borrow contract & `attached_buf` rename in `src/libarcx/core/json_writer.h` and `src/libarcx/core/json_writer.c`.
3. **Error Categories, RFC 8259 Strictness, & Envelope Guard (`7def62f`):**
   - Distinct error categories: `ARCX_ERR_RESOURCE_LIMIT` on buffer `max_capacity` exhaustion, `ARCX_ERR_INTERNAL` on `malloc`/`realloc` OOM or callback overrun, `ARCX_ERR_IO` on callback error or 0-progress stall.
   - `scripts/verify_p1_05_json.py` rejects non-RFC 8259 `NaN`, `Infinity`, and `-Infinity` via `parse_constant`.
   - `arcx_json_envelope_end()` verifies `envelope_active`, `!envelope_ended`, `!envelope_corrupted`, `doc_state == IN_CONTAINER`, `depth == 2`, `frames[0/1]` `OBJECT`, and zero dangling keys prior to emitting bytes.

---

## 2. Final Source Verification Matrix (`c5e8cb7a0d02cfc0ceecfcdbff07bd04371766bc`)

### 2.1 Local Verification (Linux Host)
| Verification | Compiler / Config | Result | Observed Details |
|---|---|---|---|
| **Linux GCC** | GCC 16.2.1 (`PORTABLE`, `-Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror`) | **PASS** (`12/12`) | `test_json_writer PASS (20+ cases + lifecycle + envelope + B1-B10)` |
| **Linux Clang** | Clang 23.1.7 (`PORTABLE`, strict `-Werror`) | **PASS** (`12/12`) | Zero compiler warnings |
| **ASan + UBSan** | Clang 23.1.7 (`ASAN_OPTIONS=detect_leaks=1`) | **PASS** (`12/12`) | Zero memory errors, zero UB, zero leaks (including OOM & rejected `B3`–`B10`) |
| **TSan** | Clang 23.1.7 (`ARCX_SANITIZER=TSAN`, zero suppression) | **PASS** (`12/12`) | Zero data-race warnings |
| **Python RFC 8259** | `scripts/verify_p1_05_json.py` (GCC & Clang) | **PASS** | `valid_scalars + valid_envelope + RAW_POSIX_hex + invalid_reject + rfc8259_constants_reject` |
| **ELF Export Audit** | `nm -D --defined-only libarcx.so` (GCC & Clang) | **PASS** (`30/30`) | Exact 30 approved symbols; `0` `arcx_json_*` or `utf8proc_*` leaks |
| **C11 / C++17 Consumers** | `find_package(arcx)` default/shared/static (GCC & Clang) | **PASS** (`6/6` each) | `version=0.1.0-dev status=UNFROZEN frozen=0 PASS` |

### 2.2 Cloud CI Verification — GitHub Actions Run [`49996390293`](https://github.com/xiaokanchengyang/arcx/actions/runs/49996390293) (`c5e8cb7`)
| CI Job (`.github/workflows/ci.yml`) | Job ID | Result | Conditional Skips in Workflow (`if:`) |
|---|---|---|---|
| `Linux (gcc)` | `154111977091` | **PASS** | `SKIPPED`: `Install Pinned Official LLVM 23.1.7` (`matrix.cc == 'clang'`), `Linux Sanitizers` (`matrix.cc == 'clang'`) |
| `Linux (clang)` | `154111977038` | **PASS** | None skipped |
| `Windows (msvc)` | `154111977037` | **PASS** | `SKIPPED`: `Install Pinned Official LLVM 23.1.7` (`matrix.compiler == 'clang'`); no Windows ASan/TSan/LibFuzzer jobs |
| `Windows (clang)` | `154111977072` | **PASS** | No Windows ASan/TSan/LibFuzzer jobs |
| `P1-03-01 Linux Deps (gcc)` | `154111977182` | **PASS** | `SKIPPED`: `Install Pinned Official LLVM 23.1.7`, `Linux Clang Sanitizers` (`matrix.cc == 'clang'`) |
| `P1-03-01 Linux Deps (clang)` | `154111976557` | **PASS** | `SKIPPED`: `Verify ENABLE_BZIP2=OFF Toggle` (`matrix.cc == 'gcc'`) |
| `P1-03-01 Windows Deps (msvc)` | `154111977015` | **PASS** | `SKIPPED`: `Install Pinned Official LLVM 23.1.7` (`matrix.compiler == 'clang'`); no `verify_p1_05_json.py` explicit step (`ctest` runs `P1_05_JsonWriter`) |
| `P1-03-01 Windows Deps (clang)` | `154111976876` | **PASS** | No `verify_p1_05_json.py` explicit step (`ctest` runs `P1_05_JsonWriter`) |

---

## 3. Redlines & Remaining Limitations
- **Preserved Redlines:** `ARCX_API_FROZEN == 0`, exact 30/30 exported symbols, `include/arcx/` untouched, zero third-party JSON dependencies, `P1-03-02` `PENDING_APPROVAL` unchanged, `P1-04` and `Backend Manager` C implementation NOT started.
- **Limitations / Scope Notes:**
  - `B1`–`B10` include explicit dirty-memory / null-pointer boundary tests (`B5`–`B8`) constructed as controlled unit fixtures; callers violating C memory lifetime rules (e.g., passing an uninitialized garbage non-zero stack struct with bogus non-NULL `data` pointer and `capacity > 0`) still violate C caller contract.
  - Callback streaming sink still emits chunks incrementally once the `256`-byte internal staging buffer fills; if a failure happens mid-stream after an earlier flush succeeded, earlier emitted bytes remain in the external sink while the writer enters permanent `sink_failed` + `ERROR` state.
  - Windows runs use MSVC `/W4 /WX` & LLVM Clang 23.1.7 via CI (`ctest` + PE 30/30 + consumers + Python strict JSON parser on `Windows (msvc)`/`Windows (clang)`); macOS `.dylib` verification remains `DEFERRED` per Phase 0 scope.
  - Project-wide `OPEN-01`–`OPEN-04` remain open; `OPEN-CI-01` remains `CLOSED / RESOLVED`.
