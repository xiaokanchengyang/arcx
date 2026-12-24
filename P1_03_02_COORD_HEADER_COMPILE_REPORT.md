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

### B. Windows Verification Status (User Testing Separately)

| Platform / Compiler | Config | `ARCX_INTERNAL_TESTS` | Result | Notes |
|---|---|---|---|---|
| Windows x64 MSVC `cl.exe` | Debug / Release | Off / On | **`PENDING_USER_WINDOWS_TEST`** | User requested to run Windows checks separately |
| Windows x64 `clang-cl` `23.1.7` | Debug / Release | Off / On | **`PENDING_USER_WINDOWS_TEST`** | Linux host lacks Windows CRT/SDK (`fatal error: 'string.h' file not found`) |
| Windows ARM64 (`/std:c11 /volatile:iso`) | Debug / Release | Off / On | **`NOT_RUN`** | No ARM64 toolchain or device in this environment |

---

## 2. Verified Linux `v1.1` Struct Sizes & Field Offsets (Identical Across GCC `16.2.1` & Clang `23.1.7`)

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
