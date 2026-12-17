# ARCX P1-05 Completion Report — Zero-Dependency Streaming JSON Writer (Lifecycle & RFC 8259 Fix Round)

**Date:** 2026-12-17
**Branch:** `phase1-p1-02b-path-engine`
**Prior P1-05 Baseline:** `dab656fd99f6daa53c228b950170841a1427abef` ([Run `49778166120`](https://github.com/xiaokanchengyang/arcx/actions/runs/49778166120) `8/8 PASS`)
**Status:** `IMPLEMENTED / LINUX_VERIFIED_CI_PENDING` (Lifecycle P1-01/P1-02 & P2 fixes verified locally on Linux GCC/Clang/ASan+UBSan/TSan/Python strict RFC 8259 parser/ELF 30/30/Consumers; full 8-platform GitHub Actions re-verification awaiting push)

---

## 1. Executive Summary & Architectural Boundaries

This round addresses lifecycle, error classification, RFC 8259 validator strictness, envelope state guard, and buffer ownership defects identified on baseline `dab656f`:

- **P1-01 (Permanent `sink_failed` Sticky Flag):**
  - Added dedicated `sink_failed` flag inside `struct arcx_json_writer` (distinct from `doc_state`).
  - Set permanently on any sink callback failure, 0-progress stall, overrun violation, or buffer sink capacity/OOM append failure.
  - `arcx_json_writer_reset()` refuses (`ARCX_STATUS_ERROR`) and NEVER clears `sink_failed`; sink callback is never invoked again after failure. Only destroy + recreate recovers.
- **P1-02 (Callback vs Buffer Reset & `has_emitted_bytes` Commit Tracking):**
  - Added explicit `has_emitted_bytes` commit tracking.
  - Callback writer (`attached_buf == NULL`): `reset()` succeeds ONLY when `has_emitted_bytes == 0 && sink_failed == 0` (explicitly discarding un-flushed internal staging bytes with 0 external sink calls). Once ANY byte is committed to the callback sink (`has_emitted_bytes != 0`), `reset()` fails (`ARCX_ERR_INVALID_ARGUMENT`, transitions to `ERROR`), preventing unseparated second JSON documents on an external stream.
  - Buffer writer (`attached_buf != NULL`): when `sink_failed == 0`, `reset()` clears the borrowed buffer via `arcx_json_buffer_clear()` and resets to `INITIAL`.
  - Repeated `arcx_json_writer_finish()` contract explicitly specified and tested: idempotent no-op returning `ARCX_STATUS_OK` (0 extra sink calls, unchanged output) when called again on an already-finished writer (`COMPLETE && !ERROR && !sink_failed`), while failing cleanly on `ERROR`/`sink_failed`/`INITIAL`/`IN_CONTAINER`.
- **P2 Fixes:**
  1. **Distinct Buffer vs Sink Error Categories:** Built-in buffer sink directly preserves `ARCX_ERR_RESOURCE_LIMIT` on `max_capacity` exhaustion and `ARCX_ERR_INTERNAL` on `malloc`/`realloc` OOM (instead of flattening into `ARCX_ERR_IO`), while callback sink errors and 0-progress stalls return `ARCX_ERR_IO` and overrun returns `ARCX_ERR_INTERNAL`.
  2. **Strict RFC 8259 Python Verifier (`scripts/verify_p1_05_json.py`):** Added `parse_constant` rejection handler explicitly rejecting non-RFC 8259 `NaN`, `Infinity`, and `-Infinity` plus self-check negative assertions.
  3. **Strict `arcx_json_envelope_end()` State Validation:** Validates `envelope_active`, `!envelope_ended`, `!envelope_corrupted` (rejecting manual early `end_object()` of `data`), `doc_state == IN_CONTAINER`, `depth == 2`, `frames[0]`/`frames[1]` both `OBJECT`, and zero dangling keys BEFORE emitting any bytes.
  4. **Explicit Buffer Ownership & Non-Owning Naming:** Renamed internal `owned_buf` -> `attached_buf` and documented in `src/libarcx/core/json_writer.h` that `buf` is a non-owning borrow that MUST outlive `arcx_json_writer_destroy()`, MUST NOT be mutated/cleared/freed externally while attached, and is NEVER freed by `arcx_json_writer_destroy()`.

---

## 2. Strict Redlines Preserved
- `ARCX_API_FROZEN == 0` (unchanged)
- `include/arcx/` untouched; zero new public APIs or headers
- `src/libarcx/libarcx.map` untouched; exact **30/30** exported symbols (`0` `arcx_json_*` or `utf8proc_*` leaks)
- Zero third-party JSON dependencies
- `P1-03-02` approval status (`PENDING_APPROVAL`) and external review state unchanged
- No `include/arcx/capability.h`, `src/libarcx/backend/`, `src/libarcx/capability/`, Backend Manager C implementation, or `P1-04` CLI (`doctor`/`backends`/`formats`) created

---

## 3. Executed Checks (2026-12-17)

| Toolchain / Check | Scope | Result | Notes |
|---|---|---|---|
| **Baseline Reference CI** (`dab656fd99f6daa53c228b950170841a1427abef`) | GitHub Actions Run `49778166120` | **PASS** (`8/8`) | Historical baseline prior to this lifecycle fix commit |
| **Linux GCC 16.2.1** (`PORTABLE`, `-Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror`) | Build + CTest `12/12` + `verify_p1_05_json.py` | **PASS** (`12/12`) | Covers 20+ base cases + L1–L6 lifecycle + E1–E6 envelope + `NaN`/`Infinity` parser rejection |
| **Linux GCC 16.2.1 ELF & Consumers** | `nm -D libarcx.so` + `find_package(arcx)` C11/C++17 default/shared/static | **PASS** (`30/30` symbols, `6/6` consumers) | `0` `arcx_json_` or `utf8proc_` symbol leaks |
| **Linux Clang 23.1.7** (`PORTABLE`, strict warnings) | Build + CTest `12/12` + `verify_p1_05_json.py` + `nm -D` + `6/6` consumers | **PASS** (`12/12`, `30/30` symbols, `6/6` consumers) | Zero compiler warnings under `-Werror` |
| **Linux Clang 23.1.7 `ASAN_UBSAN`** (`ASAN_OPTIONS=detect_leaks=1`) | Build + CTest `12/12` | **PASS** (`12/12`, zero leaks/UB) | Verified OOM & sticky error/lifecycle cleanup |
| **Linux Clang 23.1.7 `TSAN`** (Zero suppression) | Build + CTest `12/12` | **PASS** (`12/12`) | Zero data-race warnings |
| **Windows MSVC / LLVM Clang 23.1.7 (CI)** | Pending push of new fix commit | **PENDING_CI** | Will run automatically on push to `origin/phase1-p1-02b-path-engine` |

---

## 4. Open Issues & Next Boundaries
- `OPEN-01`–`OPEN-04` remain unchanged; `OPEN-CI-01` remains `CLOSED / RESOLVED`.
- `P1-04` and `Backend Manager` C implementation remain strictly **NOT STARTED**.
