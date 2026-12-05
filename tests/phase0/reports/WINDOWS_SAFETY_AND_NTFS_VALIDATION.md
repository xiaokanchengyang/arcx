# P0-09 & P0-11 Windows Safety, NTFS & DLL Validation Report

- **Target Environment:** `Microsoft Windows NT 10.0.26300.0` (real local NTFS `C:\ARCX-Windows-Test`, Medium Mandatory Level standard user session)
- **Toolchains Tested:**
  - `clang version 23.1.4` (`Target: x86_64-pc-windows-msvc`), `clang++`, `clang-cl`, `lld-link`, `llvm-readobj`
  - `Microsoft (R) C/C++ Optimizing Compiler Version 19.52.37029 for x64` (`MSVC 14.52.37025`)
- **Sources & Runner:** [`../run_windows_checks.ps1`](../run_windows_checks.ps1), [`../p0_09_windows_safety/src/main.c`](../p0_09_windows_safety/src/main.c), [`../p0_11_abi_prototype/`](../p0_11_abi_prototype/)
- **Raw Logs:**
  - [`p0_09_windows_env_summary.log`](p0_09_windows_env_summary.log)
  - [`p0_09_windows_safety_clang.log`](p0_09_windows_safety_clang.log)
  - [`p0_09_windows_safety_msvc_cl.log`](p0_09_windows_safety_msvc_cl.log)
  - [`p0_11_windows_dll.log`](p0_11_windows_dll.log)

---

## 1. Execution Summary (`ALL 12 EXIT CODES = 0`)

| Check | Toolchain | Exit Code | Outcome |
|---|---|---:|---|
| `P0-09` build & NTFS safety run (`clang -std=c11 -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror`) | LLVM `clang 23.1.4` (`x86_64-pc-windows-msvc`) | `0` / `0` | **`PASS`** |
| `P0-09` build & NTFS safety run (`cl /nologo /std:c11 /W4 /WX`) | MSVC `cl 19.52.37029` x64 | `0` / `0` | **`PASS`** |
| `P0-11` DLL & consumers (`arcx_proto.dll`, `arcx_proto_cpp.dll`, C11/C++17 consumers) | `clang` / `clang++` + `lld-link` | All `0` (5 builds + 3 runs) | **`PASS`** |
| `P0-11` PE COFF export audit (`llvm-readobj --coff-exports`) | LLVM `23.1.4` | `0` | **`PASS`** |

---

## 2. `P0-09` Real NTFS & Win32 Findings (Identical Across `clang` and MSVC `cl`)

1. **Strict UTF-8 -> UTF-16LE (`MultiByteToWideChar` + `MB_ERR_INVALID_CHARS`):**
   - Valid ASCII and multi-byte Chinese + emoji (`dir/中文_🚀.txt`) converted with `win_err=0`.
   - Invalid bytes (`\xFF\xFE`), truncated UTF-8 (`\xE4\xB8`), and surrogate code point (`\xED\xA0\x80`) rejected with `ERR_INVALID_UTF8` (`win_err=1113`, `ERROR_NO_UNICODE_TRANSLATION`).
2. **Windows Relative Path Security Validator (12/12 cases):**
   - Rejected drive prefix (`C:\...`), UNC (`\\server\share\...`), raw device path (`\\?\C:\...`), traversal (`a\..\...`, `../...`), reserved device names (`CON`, `sub/nul.tar.gz`, `sub/COM1.txt`), trailing space/dot (`sub/evil `, `sub/evil.`), and illegal chars (`sub/a:b.txt`); accepted `sub/ok_中文.txt`.
3. **`\\?\` Long Path (>320 UTF-16 code units) & Non-Recursive Cleanup:**
   - Verified 65-level deep creation + `win_rm_tree_non_recursive` iterative heap-stack deletion at **`len~357 wchar (>320)`**: `status=OK`, `non_rec_cleanup=OK`.
4. **Unprivileged Directory Junction & `FILE_FLAG_OPEN_REPARSE_POINT` Defense:**
   - Created real NTFS Directory Junction without Administrator elevation via `FSCTL_SET_REPARSE_POINT` (`rc=0 err=0 method=FSCTL_SET_REPARSE_POINT`).
   - Extraction attempt targeting `sym_dir/pwned.txt` was blocked cleanly with **`ERR_REPARSE_POINT`** (`outside_file_exists=0`), and sandbox cleanup removed only the junction itself (`Sandbox cleanup rc=0`).
   - *Operational Discovery:* Windows `Low Mandatory Level` (`S-1-16-4096`) sandboxed shell processes receive `ERROR_ACCESS_DENIED (5)` on `FSCTL_SET_REPARSE_POINT` / `mklink /J`; running under a standard unprivileged `Medium Mandatory Level` session works natively.
5. **File Lock Semantics (`MoveFileExW` vs `CreateFileW`) — Critical Real-OS Finding:**
   - `move_fresh_target`: `ok=1 win_err=0`.
   - `move_locked_replace`: Holding target `locked_dst.txt` open via `GENERIC_READ, FILE_SHARE_READ` (without `FILE_SHARE_DELETE`) caused `MoveFileExW(..., MOVEFILE_REPLACE_EXISTING)` to fail with **`win_err=5 (ERROR_ACCESS_DENIED)`**, NOT `ERROR_SHARING_VIOLATION (32)`.
   - `open_locked_write`: Concurrent `CreateFileW(..., GENERIC_WRITE, 0, ...)` against the same held file returned **`win_err=32 (ERROR_SHARING_VIOLATION)`**.
   - **Design Action Recorded:** ARCX Windows Mode B / atomic commit failure diagnostics MUST treat BOTH **`ERROR_SHARING_VIOLATION (32)`** and **`ERROR_ACCESS_DENIED (5)`** (when replacing an in-use file) as lock/conflict contention `IO_ERROR` causes rather than assuming only error `32`.
6. **Real NTFS Volume Semantics (`P0-10` Windows Volume Supplement):**
   - `Readme.md` vs `README.MD`: **`COLLIDED (win_err=80)`** (`ERROR_FILE_EXISTS`), confirming case-insensitive NTFS semantics.
   - `café` NFC (`U+00E9`) vs `cafe\u0301` NFD (`e + U+0301`): **`DISTINCT (win_err=0)`**, empirically confirming NTFS preserves UTF-16 code units without APFS-style canonical normalization folding (matching `utf8proc_tolower()` in `NTFS_WIN32` collision strategy).

---

## 3. `P0-11` Windows DLL & Cross-Language ABI Verification (`PASS`)

- **Cross-Compiler / Cross-Language Link & Run:** Both pure C11 (`arcx_proto.dll`) and hidden C++17 (`arcx_proto_cpp.dll`) DLLs linked via `.lib` import libraries cleanly with C11 and C++17 `.exe` consumers (`__declspec(dllexport)`/`__declspec(dllimport)`, `__cdecl`).
- **Layout Parity:** All 3 consumers verified `layout_match=YES sizeof(opts)=24 align=8 sizeof(enum)=4`.
- **COFF-x86-64 Export Audit (`llvm-readobj --coff-exports`):** Both `arcx_proto.dll` and `arcx_proto_cpp.dll` export ONLY the exact 9 C symbols (`arcx_proto_abi_version`, `arcx_proto_alloc_summary`, `arcx_proto_ctx_create`, `arcx_proto_ctx_destroy`, `arcx_proto_ctx_query_budget`, `arcx_proto_free`, `arcx_proto_get_layout`, `arcx_proto_options_init`, `arcx_proto_version_string`), with zero C++ name-mangled leaks.
- **Note Remaining Future CI Check:** Explicit `/MD` vs `/MT` cross-CRT heap stress check remains recommended when CI Windows Runner matrix expands, while current DLL boundary allocation ownership (`arcx_proto_alloc_summary` -> `arcx_proto_free`) ran cleanly under `x86_64-pc-windows-msvc`.
