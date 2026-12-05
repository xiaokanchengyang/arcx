# P0-10 Linux & Windows Path Normalization & Collision Report (`PARTIAL`)

- **Overall Status:** **`PARTIAL`** *(Strictly NOT marked `PASS`: Linux simulated policies + Linux real ext4 + Windows 11 real NTFS are verified; **macOS APFS real filesystem validation is `DEFERRED`** to an independent post-Phase-0 stage.)*
- **Breakdown by Validation Layer:**
  1. **Linux Simulated Policy Matrix (`p0_10_path_normalization` via `utf8proc 2.12.0`):** **`PASS`** (`20` cases × `4` FS policies = `80` checks across GCC, Clang, ASan+UBSan; `0` actionable `clang-tidy` warnings)
  2. **Linux Real POSIX/ext4 Filesystem Checks (`P0-08`):** **`PASS`** (`openat`/`O_NOFOLLOW`/`O_EXCL`/`fstatat`/`renameat2` + non-recursive stack)
  3. **Windows 11 Real NTFS Volume Checks (`P0-09` Sections 1, 2, 3, 4, 6):** **`PASS`** (`Microsoft Windows NT 10.0.26300.0`, `clang 23.1.4` & `cl 19.52.37029` x64)
  4. **macOS Real APFS Volume Checks:** **`DEFERRED`** *(Not executed in this round; only in-memory `ARCX_FS_MACOS_APFS` logic is simulated.)*
- **Source & Harness:** [`CMakeLists.txt`](../p0_10_path_normalization/CMakeLists.txt), [`main.c`](../p0_10_path_normalization/src/main.c), [`run.sh`](../p0_10_path_normalization/run.sh)
- **Raw Logs:**
  - Simulated Linux Matrix: [`p0_10_path_normalization.log`](p0_10_path_normalization.log) (GCC), [`p0_10_path_normalization_clang.log`](p0_10_path_normalization_clang.log) (Clang), [`p0_10_path_normalization_asan.log`](p0_10_path_normalization_asan.log) (ASan+UBSan)
  - Real Windows NTFS Evidence: [`p0_09_windows_safety_clang.log`](p0_09_windows_safety_clang.log), [`p0_09_windows_safety_msvc_cl.log`](p0_09_windows_safety_msvc_cl.log)

---

## 1. Architecture & Unicode Dependency Evaluation (`utf8proc 2.12.0`, MIT)

1. **Strict Three-Way Separation (`arcx_prepared_path_t`):**
   - `raw_bytes` + `raw_len` + `enc`: byte-exact immutable archive identity (`raw=INTACT` verified on every accepted path; NEVER normalized before extraction/re-archiving).
   - `display_utf8`: NUL-terminated safe display string (escaping non-UTF-8 bytes & ASCII control chars as `\xHH`).
   - `collision_key`: per-component in-memory comparison key computed strictly according to target filesystem policy prior to any disk I/O.
2. **Unicode Library Selection (`utf8proc 2.12.0`, Unicode `18.0.0`, MIT/Expat):**
   - Host dynamic library footprint: `358 KB` pure C, zero C++ runtime dependency (`libicuuc.so` is `2.1 MB` + ICU data + `libstdc++`).
   - Adopted primitives: `utf8proc_iterate()`, `utf8proc_tolower()` (for NTFS 1:1 `$UpCase`-aligned folding), and `utf8proc_map(..., UTF8PROC_STABLE | UTF8PROC_DECOMPOSE | UTF8PROC_CASEFOLD)` (for `MACOS_APFS` & `CROSS_STRICT`).

---

## 2. Simulated Policy Matrix (`20 Cases × 4 Policies = 80 Scenarios`, Linux Userspace)

> **Important Distinction:** This table tests **in-memory simulated FS policy keys** using `utf8proc 2.12.0` on Linux. Real kernel filesystem tests are documented separately in Section 3 below.

| Case | Scenario Covered | `POSIX_BYTES` | `NTFS_WIN32` | `MACOS_APFS` | `CROSS_STRICT` |
|---|---|---|---|---|---|
| `01_nfc_vs_nfd_cafe` | NFC (`café.txt`) vs NFD (`cafe\u0301.txt`) | `OK / OK` | `OK / OK` | **`ERR_COLLISION_UNICODE_NORM`** | **`ERR_COLLISION_UNICODE_NORM`** |
| `02_ascii_case` | ASCII case (`Readme.md` vs `README.MD`) | `OK / OK` | **`ERR_COLLISION_CASE`** | **`ERR_COLLISION_CASE`** | **`ERR_COLLISION_CASE`** |
| `03_unicode_case_eacute` | Unicode case (`cafÉ.txt` vs `café.txt`) | `OK / OK` | **`ERR_COLLISION_CASE`** | **`ERR_COLLISION_CASE`** | **`ERR_COLLISION_CASE`** |
| `04_unicode_case_greek` | Unicode case (`Ω.txt` vs `ω.txt`) | `OK / OK` | **`ERR_COLLISION_CASE`** | **`ERR_COLLISION_CASE`** | **`ERR_COLLISION_CASE`** |
| `05_german_sharp_s` | Case folding (`straße.txt` vs `STRASSE.txt`) | `OK / OK` | `OK / OK` *(1:1 `$UpCase`)* | **`ERR_COLLISION_CASE`** *(full `CASEFOLD`)* | **`ERR_COLLISION_CASE`** |
| `06_nfc_plus_case` | NFC+Case (`CAFÉ.txt` vs `cafe\u0301.txt`) | `OK / OK` | `OK / OK` *(NFC != NFD on NTFS)* | **`ERR_COLLISION_CASE`** | **`ERR_COLLISION_CASE`** |
| `07_duplicate_exact` | Exact duplicate (`sub/file.bin` ×2) | **`ERR_COLLISION_EXACT`** | **`ERR_COLLISION_EXACT`** | **`ERR_COLLISION_EXACT`** | **`ERR_COLLISION_EXACT`** |
| `08_file_then_subfile` | File vs subdir (`pkg/item` vs `pkg/item/sub.txt`) | **`ERR_COLLISION_FILE_DIR`** | **`ERR_COLLISION_FILE_DIR`** | **`ERR_COLLISION_FILE_DIR`** | **`ERR_COLLISION_FILE_DIR`** |
| `09_dir_then_samefile` | Dir vs case-folded file (`pkg/obj` dir vs `pkg/OBJ`) | `OK / OK` | **`ERR_COLLISION_FILE_DIR`** | **`ERR_COLLISION_FILE_DIR`** | **`ERR_COLLISION_FILE_DIR`** |
| `10_backslash_sep` | Backslash separator (`sub\evil.txt`) | **`ERR_BACKSLASH_SEP`** | **`ERR_BACKSLASH_SEP`** | **`ERR_BACKSLASH_SEP`** | **`ERR_BACKSLASH_SEP`** |
| `11_win_reserved_con` | Windows reserved device (`CON`) | `OK` (`raw=INTACT`) | **`ERR_WIN_RESERVED`** | `OK` (`raw=INTACT`) | **`ERR_WIN_RESERVED`** |
| `12_win_reserved_nul_ext` | Reserved stem + ext (`sub/nul.tar.gz`) | `OK` | **`ERR_WIN_RESERVED`** | `OK` | **`ERR_WIN_RESERVED`** |
| `13_win_illegal_colon` | Windows illegal char (`sub/a:b.txt`) | `OK` | **`ERR_WIN_ILLEGAL_CHAR`** | `OK` | **`ERR_WIN_ILLEGAL_CHAR`** |
| `14_trailing_space` | Trailing space (`sub/name `) | `OK` | **`ERR_TRAILING_SPACE_DOT`** | `OK` | **`ERR_TRAILING_SPACE_DOT`** |
| `15_trailing_dot` | Trailing dot (`sub/name.`) | `OK` | **`ERR_TRAILING_SPACE_DOT`** | `OK` | **`ERR_TRAILING_SPACE_DOT`** |
| `16_raw_non_utf8_posix` | Raw non-UTF-8 (`bin/\xFF\xFE.dat` ×2) | `OK / ERR_COLLISION_EXACT` | **`ERR_INVALID_UTF8`** | **`ERR_INVALID_UTF8`** | **`ERR_INVALID_UTF8`** |
| `17_valid_emoji_zh` | Valid UTF-8 (`dir/中文_🚀.txt`) | `OK` (`raw=INTACT`) | `OK` (`raw=INTACT`) | `OK` (`raw=INTACT`) | `OK` (`raw=INTACT`) |
| `18_dup_slash_collapse` | Dup target after `/` collapse (`sub//file.bin` vs `sub/file.bin`) | **`ERR_COLLISION_EXACT`** | **`ERR_COLLISION_EXACT`** | **`ERR_COLLISION_EXACT`** | **`ERR_COLLISION_EXACT`** |
| `19_trailing_space_dot_mix` | Mixed trailing space+dot (`sub/evil . `) | `OK` (`raw=INTACT`) | **`ERR_TRAILING_SPACE_DOT`** | `OK` (`raw=INTACT`) | **`ERR_TRAILING_SPACE_DOT`** |
| `20_case_file_vs_subdir` | Case-folded file vs subdir (`pkg/sub` vs `PKG/SUB/leaf.txt`) | `OK / OK` | **`ERR_COLLISION_FILE_DIR`** | **`ERR_COLLISION_FILE_DIR`** | **`ERR_COLLISION_FILE_DIR`** |

---

## 3. Real OS Filesystem Verification vs Deferred Platforms

| Target OS & Real Filesystem | Evidence Source | What Was Actually Executed on Real Kernel FS | Status |
|---|---|---|---|
| **Linux real `ext4` / POSIX** | `P0-08` (`p0_08_posix_safety*.log`) | Real `openat(O_NOFOLLOW\|O_DIRECTORY\|O_EXCL)` traversal, duplicate target `EEXIST`, file/dir `ENOTDIR`/`EISDIR`, `renameat2(RENAME_NOREPLACE)`, symlink rejection | **`PASS`** |
| **Windows 11 real `NTFS`** (`10.0.26300.0`) | `P0-09` Section 6 (`p0_09_windows_safety_*.log`) | Real `CreateFileW(..., CREATE_NEW)` on `C:\ARCX-Windows-Test`: `Readme.md` vs `README.MD` -> **`COLLIDED (win_err=80)`**; `café` NFC (`U+00E9`) vs NFD (`e + U+0301`) -> **`DISTINCT (win_err=0)`**; Win32 reserved/trailing space/dot/separator validation + `\\?\` `357 wchar` paths + Junction guard | **`PASS`** |
| **macOS real `APFS`** | — | **NOT executed in this round** (only simulated via `ARCX_FS_MACOS_APFS` policy in `P0-10`) | **`DEFERRED`** |

---

## 4. Known Real-Volume Caveats
- **Overall `P0-10` classification MUST stay `PARTIAL`** until real macOS APFS volume verification passes in an independent macOS phase (`DEFERRED` here).
- **Unicode Version Skew:** Host filesystem `$UpCase` tables (formatted at NTFS volume creation time) or future OS releases vs `utf8proc` Unicode `18.0.0` may differ slightly on newly assigned exotic scripts; `CROSS_STRICT` errs conservatively on the safe side.
