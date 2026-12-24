# ARCX P1-03-02 TASK A3 — Standalone `coord_internal.h` Compile & Layout Verification Report

- **Target Header:** [`src/libarcx/coord/coord_internal.h`](src/libarcx/coord/coord_internal.h) (Frozen v1.0)
- **Baseline HEAD:** `b69431eb03a684083c87853edd93b05462361493` (`b69431e`, `phase1-p1-03-02-prerequisites`)
- **Host Environment:** Linux x86-64 (`gcc 16.2.1 20260810`, `clang 23.1.7`, `clang-cl 23.1.7` target `x86_64-pc-windows-msvc` without Windows CRT/SDK; no MSVC `cl.exe`, no `mingw-w64`)
- **Strict Flags (Linux):** `-std=c11 -Wall -Wextra -Wpedantic -Wcast-qual -Wconversion -Wsign-conversion -Wshadow -Wstrict-prototypes -Werror -Iinclude -Isrc/libarcx`
- **Harness:** Temporary standalone C program outside repo (`/home/sora/.gemini/antigravity/brain/249cc37f-aeb1-4faf-a346-11a6c28c21c7/scratch/coord_header_check.c`), `#include "coord/coord_internal.h"` only (zero Coordinator `.c` files).

---

## 1. Platform & Configuration Matrix

| Platform / Compiler | Config | `ARCX_INTERNAL_TESTS` | Result | Notes |
|---|---|---|---|---|
| Linux GCC `16.2.1` | Debug (`-g -O0`) | Undefined | **PASS** | 0 warnings, 0 errors, `_Static_assert`s passed, executed layout binary |
| Linux GCC `16.2.1` | Debug (`-g -O0`) | Defined | **PASS** | 0 warnings, 0 errors, `_Static_assert`s passed, executed layout binary |
| Linux GCC `16.2.1` | Release (`-O2 -DNDEBUG`) | Undefined | **PASS** | 0 warnings, 0 errors, `_Static_assert`s passed, executed layout binary |
| Linux GCC `16.2.1` | Release (`-O2 -DNDEBUG`) | Defined | **PASS** | 0 warnings, 0 errors, `_Static_assert`s passed, executed layout binary |
| Linux Clang `23.1.7` | Debug (`-g -O0`) | Undefined | **PASS** | 0 warnings, 0 errors, `_Static_assert`s passed, executed layout binary |
| Linux Clang `23.1.7` | Debug (`-g -O0`) | Defined | **PASS** | 0 warnings, 0 errors, `_Static_assert`s passed, executed layout binary |
| Linux Clang `23.1.7` | Release (`-O2 -DNDEBUG`) | Undefined | **PASS** | 0 warnings, 0 errors, `_Static_assert`s passed, executed layout binary |
| Linux Clang `23.1.7` | Release (`-O2 -DNDEBUG`) | Defined | **PASS** | 0 warnings, 0 errors, `_Static_assert`s passed, executed layout binary |
| Windows MSVC `cl.exe` | Debug / Release | Off / On | **`NOT_RUN`** | Host is Linux; `cl.exe` not installed (run on Windows x64 dev host or Windows CI) |
| Windows `clang-cl` | Debug / Release | Off / On | **`NOT_RUN`** | `/usr/bin/clang-cl` (`23.1.7`, target `x86_64-pc-windows-msvc`) failed with `fatal error: 'string.h' file not found` (missing Windows CRT/SDK on Linux) |
| Windows ARM64 | Debug / Release | Off / On | **`NOT_RUN`** | No ARM64 toolchain or hardware available |

---

## 2. Verified Linux Struct Sizes & Field Offsets (Identical Across GCC `16.2.1` & Clang `23.1.7`)

| Struct / Field | Debug (`NDEBUG=0`) PROD | Debug (`NDEBUG=0`) TESTS | Release (`NDEBUG=1`) PROD | Release (`NDEBUG=1`) TESTS |
|---|---:|---:|---:|---:|
| `arcx_coord_commit_permit` (`sizeof / align`) | `24 / 8` | `24 / 8` | `16 / 8` | `16 / 8` |
| `offsetof(commit_permit, debug_thread_uid)` | `16` | `16` | N/A | N/A |
| `arcx_coord_in_flight_slot` (`sizeof / align`) | `24 / 8` | `24 / 8` | `24 / 8` | `24 / 8` |
| `arcx_coord_destroy_diag` (`sizeof / align`) | `16 / 8` | `16 / 8` | `16 / 8` | `16 / 8` |
| `arcx_coord_reset_err_slot` (`sizeof / align`) | `32 / 8` | `32 / 8` | `32 / 8` | `32 / 8` |
| `arcx_coord_reset_diag` (`sizeof / align`) | `96 / 8` | `96 / 8` | `96 / 8` | `96 / 8` |
| `arcx_backend_coordinator` (`sizeof / align`) | `304 / 8` | `408 / 8` | `304 / 8` | `408 / 8` |
| `offsetof(coord, cache_mutex)` | `24` | `24` | `24` | `24` |
| `offsetof(coord, zip_gate_mutex)` | `112` | `112` | `112` | `112` |
| `offsetof(coord, reset_diag)` | `208` | `208` | `208` | `208` |
| `sizeof(coord.test_cnt)` | N/A | `100` | N/A | `100` |

### Key Verification Takeaways
1. All production member offsets (`cache_mutex=24`, `zip_gate_mutex=112`, `reset_diag=208`) are **100% invariant** across Debug/Release and `ARCX_INTERNAL_TESTS` off/on.
2. `test_cnt` (`100` bytes) is strictly appended at the tail of `arcx_backend_coordinator` (`304` -> `408` bytes with 4-byte tail alignment padding).
3. `debug_thread_uid` sits at naturally 8-byte-aligned offset `16` in Debug and disappears cleanly in Release (`16` bytes total).
4. **Gate status:** Linux GCC/Clang checks = **8/8 PASS**; Windows MSVC & `clang-cl` checks = **`NOT_RUN`** (must be executed on a Windows x64 host with MSVC + LLVM 23.1.7 before checking off the Part B cross-platform header gate).
