# ARCX P1-03-02 Coordinator Header Compile & Layout Verification Report (`v1.0` & `v1.1`)

- **Target Header:** [`src/libarcx/coord/coord_internal.h`](src/libarcx/coord/coord_internal.h) (Candidate v1.1 Freeze)
- **Baseline HEAD:** `a1c872801c7c220347abdbe14e5d4afb438235e7` (`a1c8728`, `phase1-p1-03-02-prerequisites`; prior v1.0 baseline `b69431e`)
- **Host Environment:** Linux x86-64 (`gcc 16.2.1 20260810`, `clang 23.1.7`, `clang-cl 23.1.7` target `x86_64-pc-windows-msvc` without Windows CRT/SDK; no MSVC `cl.exe`, no `mingw-w64`)
- **Strict Flags (Linux v1.1):** `-std=c11 -Wall -Wextra -Wpedantic -Wcast-qual -Wconversion -Wsign-conversion -Wshadow -Wstrict-prototypes -Wmissing-field-initializers -Werror -Iinclude -Isrc/libarcx`
- **Static Asserts Verified (`grep`):** `14` in §1, **`23` total** in `coord_internal.h`

---

## 1. Platform & Configuration Matrix

### A. Linux `v1.1` Candidate (10/10 PASS — Instantiates `ARCX_COORD_COMMIT_PERMIT_INIT` & Non-`const` `arcx_coord_pause_fn`)

| Platform / Compiler | Config | `ARCX_INTERNAL_TESTS` | Check Type | Result | Notes |
|---|---|---|---|---|---|
| Linux GCC `16.2.1` | Debug (`-g -O0`) | Off | Build & Run | **PASS** | `permit.active=0, kind=0, owner=(nil)`, 0 warnings |
| Linux GCC `16.2.1` | Debug (`-g -O0`) | On | Build & Run | **PASS** | `sizeof(coord)=408`, `sizeof(test_cnt)=100`, 0 warnings |
| Linux GCC `16.2.1` | Release (`-O2 -DNDEBUG`) | Off | Build & Run | **PASS** | `sizeof(permit)=16`, `sizeof(coord)=304`, 0 warnings |
| Linux GCC `16.2.1` | Release (`-O2 -DNDEBUG`) | On | Build & Run | **PASS** | `sizeof(permit)=16`, `sizeof(coord)=408`, 0 warnings |
| Linux GCC `16.2.1` | Debug (`-g -O0`) | On | `CHECK_PAUSE_CALL` (`-fsyntax-only`) | **PASS** | Non-`const` `arcx_coord_pause_fn` -> `arcx_coord_get_state_for_test` (0 `-Wcast-qual` warnings) |
| Linux Clang `23.1.7` | Debug (`-g -O0`) | Off | Build & Run | **PASS** | 0 warnings |
| Linux Clang `23.1.7` | Debug (`-g -O0`) | On | Build & Run | **PASS** | 0 warnings |
| Linux Clang `23.1.7` | Release (`-O2 -DNDEBUG`) | Off | Build & Run | **PASS** | 0 warnings |
| Linux Clang `23.1.7` | Release (`-O2 -DNDEBUG`) | On | Build & Run | **PASS** | 0 warnings |
| Linux Clang `23.1.7` | Debug (`-g -O0`) | On | `CHECK_PAUSE_CALL` (`-fsyntax-only`) | **PASS** | Non-`const` `arcx_coord_pause_fn` -> `arcx_coord_get_state_for_test` (0 `-Wcast-qual` warnings) |

*(Prior Linux `v1.0` @ `b69431e`: GCC `16.2.1` & Clang `23.1.7` 8/8 PASS.)*

### B. Windows x64 Verification Status (User Verified @ `5df40cb` — **12/12 PASS**)

- **MSVC:** `Microsoft (R) C/C++ Optimizing Compiler Version 19.52.37032 for x64` (`vcvars64.bat`)
- **`clang-cl`:** `clang version 23.1.7 (6532c21545b74e8dbc62183785d397da73e2442e)`, Target `x86_64-pc-windows-msvc`
- **Strict Flags:** `/nologo /TC /std:c11 /W4 /WX /utf-8` (plus `-Wmissing-field-initializers -Werror` extra checks on `clang-cl`)

| Platform / Compiler | Config | `ARCX_INTERNAL_TESTS` | Check Type | Result | Notes |
|---|---|---|---|---|---|
| Windows x64 MSVC `19.52.37032` | Debug (`/Od /Zi`) | Off | Build & Run | **PASS** | `EXITCODE=0`, `sizeof(coord)=240`, `sizeof(permit)=24`, 0 warnings |
| Windows x64 MSVC `19.52.37032` | Debug (`/Od /Zi`) | On | Build & Run | **PASS** | `EXITCODE=0`, `sizeof(coord)=344`, `sizeof(test_cnt)=100`, 0 warnings |
| Windows x64 MSVC `19.52.37032` | Release (`/O2 /DNDEBUG`) | Off | Build & Run | **PASS** | `EXITCODE=0`, `sizeof(coord)=240`, `sizeof(permit)=16`, 0 warnings |
| Windows x64 MSVC `19.52.37032` | Release (`/O2 /DNDEBUG`) | On | Build & Run | **PASS** | `EXITCODE=0`, `sizeof(coord)=344`, `sizeof(permit)=16`, 0 warnings |
| Windows x64 MSVC `19.52.37032` | Debug | On | `CHECK_PAUSE_CALL` (`/Zs`) | **PASS** | `EXITCODE=0`, 0 warnings (no `const` discard) |
| Windows x64 `clang-cl 23.1.7` | Debug (`/Od /Zi`) | Off | Build & Run | **PASS** | `EXITCODE=0`, `sizeof(coord)=240`, `sizeof(permit)=24`, 0 warnings |
| Windows x64 `clang-cl 23.1.7` | Debug (`/Od /Zi`) | On | Build & Run | **PASS** | `EXITCODE=0`, `sizeof(coord)=344`, `sizeof(test_cnt)=100`, 0 warnings |
| Windows x64 `clang-cl 23.1.7` | Release (`/O2 /DNDEBUG`) | Off | Build & Run | **PASS** | `EXITCODE=0`, `sizeof(coord)=240`, `sizeof(permit)=16`, 0 warnings |
| Windows x64 `clang-cl 23.1.7` | Release (`/O2 /DNDEBUG`) | On | Build & Run | **PASS** | `EXITCODE=0`, `sizeof(coord)=344`, `sizeof(permit)=16`, 0 warnings |
| Windows x64 `clang-cl 23.1.7` | Debug | On | `CHECK_PAUSE_CALL` (`/Zs`) | **PASS** | `EXITCODE=0`, 0 warnings (no `const` discard) |
| Windows x64 `clang-cl 23.1.7` | Extra | Off | `-Wmissing-field-initializers -Werror` (`/Zs`) | **PASS** | `EXITCODE=0`, `ARCX_COORD_COMMIT_PERMIT_INIT` clean |
| Windows x64 `clang-cl 23.1.7` | Extra | On | `-Wmissing-field-initializers -Werror` (`/Zs`) | **PASS** | `EXITCODE=0`, `ARCX_COORD_COMMIT_PERMIT_INIT` clean |
| Windows ARM64 (`/std:c11 /volatile:iso`) | Debug / Release | Off / On | — | **`NOT_RUN`** | No ARM64 toolchain or hardware |

---

## 2. Verified `v1.1` Struct Sizes & Field Offsets (Linux & Windows x64)

| Struct / Field | Linux GCC/Clang (D PROD / D TESTS / R PROD / R TESTS) | Win x64 `cl`/`clang-cl` (D PROD / D TESTS / R PROD / R TESTS) | Notes |
|---|---|---|---|
| `arcx_coord_commit_permit` (`sizeof / align`) | `24/8` · `24/8` · `16/8` · `16/8` | `24/8` · `24/8` · `16/8` · `16/8` | Identical cross-platform |
| `offsetof(commit_permit, debug_thread_uid)` | `16` · `16` · N/A · N/A | `16` · `16` · N/A · N/A | Identical cross-platform |
| `arcx_coord_in_flight_slot` (`sizeof / align`) | `24/8` · `24/8` · `24/8` · `24/8` | `24/8` · `24/8` · `24/8` · `24/8` | Identical cross-platform |
| `arcx_coord_destroy_diag` (`sizeof / align`) | `16/8` · `16/8` · `16/8` · `16/8` | `16/8` · `16/8` · `16/8` · `16/8` | Identical cross-platform |
| `arcx_coord_reset_err_slot` (`sizeof / align`) | `32/8` · `32/8` · `32/8` · `32/8` | `32/8` · `32/8` · `32/8` · `32/8` | Identical cross-platform |
| `arcx_coord_reset_diag` (`sizeof / align`) | `96/8` · `96/8` · `96/8` · `96/8` | `96/8` · `96/8` · `96/8` · `96/8` | Identical cross-platform |
| `arcx_backend_coordinator` (`sizeof / align`) | `304/8` · `408/8` · `304/8` · `408/8` | `240/8` · `344/8` · `240/8` · `344/8` | `SRWLOCK` smaller than `pthread_mutex_t` |
| `offsetof(coord, cache_mutex)` | `24` (all 4) | `24` (all 4) | Invariant PROD vs TESTS |
| `offsetof(coord, zip_gate_mutex)` | `112` (all 4) | `80` (all 4) | Invariant PROD vs TESTS |
| `offsetof(coord, reset_diag)` | `208` (all 4) | `144` (all 4) | Invariant PROD vs TESTS |
| `sizeof(coord.test_cnt)` | N/A · `100` · N/A · `100` | N/A · `100` · N/A · `100` | Tail-appended only |
