# P0-10 Cross-Platform Path Normalization & Collision Validation Report

- **Source & Harness:** [CMakeLists.txt](file:///home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack/tests/phase0/p0_10_path_normalization/CMakeLists.txt), [main.c](file:///home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack/tests/phase0/p0_10_path_normalization/src/main.c), [run.sh](file:///home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack/tests/phase0/p0_10_path_normalization/run.sh)
- **Raw Logs:** [p0_10_path_normalization.log](file:///home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack/tests/phase0/reports/p0_10_path_normalization.log) (GCC 16.2.1), [p0_10_path_normalization_clang.log](file:///home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack/tests/phase0/reports/p0_10_path_normalization_clang.log) (Clang 23.1.5), [p0_10_path_normalization_asan.log](file:///home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack/tests/phase0/reports/p0_10_path_normalization_asan.log) (ASan+UBSan)

---

## 1. Architecture & Unicode Dependency Evaluation

1. **Strict Three-Way Representation (`arcx_prepared_path_t`):**
   - `raw_bytes` + `raw_len` + `enc`: byte-exact immutable archive identity (verified `raw=INTACT` on every accepted path across all tests; NEVER normalized before extraction/re-archiving).
   - `display_utf8`: NUL-terminated safe display string (escaping non-UTF-8 bytes & ASCII control chars as `\xHH`).
   - `collision_key`: per-component in-memory comparison key computed strictly according to target filesystem policy before any disk I/O occurs.
2. **Unicode Library Selection (`utf8proc 2.12.0`, Unicode `18.0.0`, MIT/Expat):**
   - On host Arch Linux: `libutf8proc.so` is **`358 KB`**, pure C with zero C++ runtime dependency (`libicuuc.so` is `2.1 MB` + ICU data + `libstdc++`).
   - Provides exact primitives needed for ARCX collision keys without heavy transitive bloat: `utf8proc_iterate()` + `utf8proc_tolower()` + `utf8proc_map(..., UTF8PROC_STABLE | UTF8PROC_DECOMPOSE | UTF8PROC_CASEFOLD)`.
   - **Recommendation:** Adopt **`utf8proc` (MIT)** as a controlled dependency (`DEPENDENCY_POLICY.md`, `ADR-0009`), pinned with explicit version reporting (`utf8proc_version()` / `utf8proc_unicode_version()`).

---

## 2. Actual Test Matrix (17 Cases × 4 Filesystem Policies — GCC, Clang, ASan+UBSan Identical)

| Case | Pair / Input | `POSIX_BYTES` | `NTFS_WIN32` | `MACOS_APFS` | `CROSS_STRICT` |
|---|---|---|---|---|---|
| `01_nfc_vs_nfd_cafe` | `dir/café.txt` (NFC) vs `dir/cafe\u0301.txt` (NFD) | `OK / OK` | `OK / OK` | **`ERR_COLLISION_UNICODE_NORM`** | **`ERR_COLLISION_UNICODE_NORM`** |
| `02_ascii_case` | `Readme.md` vs `README.MD` | `OK / OK` | **`ERR_COLLISION_CASE`** | **`ERR_COLLISION_CASE`** | **`ERR_COLLISION_CASE`** |
| `03_unicode_case_eacute` | `cafÉ.txt` vs `café.txt` | `OK / OK` | **`ERR_COLLISION_CASE`** | **`ERR_COLLISION_CASE`** | **`ERR_COLLISION_CASE`** |
| `04_unicode_case_greek` | `Ω.txt` vs `ω.txt` | `OK / OK` | **`ERR_COLLISION_CASE`** | **`ERR_COLLISION_CASE`** | **`ERR_COLLISION_CASE`** |
| `05_german_sharp_s` | `straße.txt` vs `STRASSE.txt` | `OK / OK` | `OK / OK` *(1:1 `$UpCase`)* | **`ERR_COLLISION_CASE`** *(full `CASEFOLD`)* | **`ERR_COLLISION_CASE`** |
| `06_nfc_plus_case` | `CAFÉ.txt` vs `cafe\u0301.txt` | `OK / OK` | `OK / OK` *(NFC != NFD on NTFS)* | **`ERR_COLLISION_CASE`** | **`ERR_COLLISION_CASE`** |
| `07_duplicate_exact` | `sub/file.bin` twice | **`ERR_COLLISION_EXACT`** | **`ERR_COLLISION_EXACT`** | **`ERR_COLLISION_EXACT`** | **`ERR_COLLISION_EXACT`** |
| `08_file_then_subfile` | `pkg/item` (file) then `pkg/item/sub.txt` | **`ERR_COLLISION_FILE_DIR`** | **`ERR_COLLISION_FILE_DIR`** | **`ERR_COLLISION_FILE_DIR`** | **`ERR_COLLISION_FILE_DIR`** |
| `09_dir_then_samefile` | `pkg/obj` (dir) then `pkg/OBJ` (file) | `OK / OK` | **`ERR_COLLISION_FILE_DIR`** | **`ERR_COLLISION_FILE_DIR`** | **`ERR_COLLISION_FILE_DIR`** |
| `10_backslash_sep` | `sub\evil.txt` | **`ERR_BACKSLASH_SEP`** | **`ERR_BACKSLASH_SEP`** | **`ERR_BACKSLASH_SEP`** | **`ERR_BACKSLASH_SEP`** |
| `11_win_reserved_con` | `CON` | `OK` (`raw=INTACT`) | **`ERR_WIN_RESERVED`** | `OK` (`raw=INTACT`) | **`ERR_WIN_RESERVED`** |
| `12_win_reserved_nul_ext` | `sub/nul.tar.gz` | `OK` | **`ERR_WIN_RESERVED`** | `OK` | **`ERR_WIN_RESERVED`** |
| `13_win_illegal_colon` | `sub/a:b.txt` | `OK` | **`ERR_WIN_ILLEGAL_CHAR`** | `OK` | **`ERR_WIN_ILLEGAL_CHAR`** |
| `14_trailing_space` | `sub/name ` | `OK` | **`ERR_TRAILING_SPACE_DOT`** | `OK` | **`ERR_TRAILING_SPACE_DOT`** |
| `15_trailing_dot` | `sub/name.` | `OK` | **`ERR_TRAILING_SPACE_DOT`** | `OK` | **`ERR_TRAILING_SPACE_DOT`** |
| `16_raw_non_utf8_posix` | `bin/\xFF\xFE.dat` (twice) | `OK / ERR_COLLISION_EXACT` | **`ERR_INVALID_UTF8`** | **`ERR_INVALID_UTF8`** | **`ERR_INVALID_UTF8`** |
| `17_valid_emoji_zh` | `dir/中文_🚀.txt` | `OK` (`raw=INTACT`) | `OK` (`raw=INTACT`) | `OK` (`raw=INTACT`) | `OK` (`raw=INTACT`) |

---

## 3. Open Items & Real Target Filesystem Caveats

- **Windows NTFS Volume Verification (`COMPLETED` via `P0-09` Section 6):** Tested on `Microsoft Windows NT 10.0.26300.0` local NTFS (`C:\ARCX-Windows-Test`): `Readme.md` vs `README.MD` collided (`win_err=80`), while NFC `café` (`U+00E9`) vs NFD `cafe\u0301` (`e + U+0301`) remained `DISTINCT` (`win_err=0`), directly confirming the `NTFS_WIN32` collision strategy ([`WINDOWS_SAFETY_AND_NTFS_VALIDATION.md`](WINDOWS_SAFETY_AND_NTFS_VALIDATION.md), [`p0_09_windows_safety_msvc_cl.log`](p0_09_windows_safety_msvc_cl.log)).
- **Remaining Real Target Check (`macOS APFS`):** Real macOS APFS volume collision testing remains queued for macOS CI runner checks (`0.3` gate).
- **Unicode Version Skew:** Host filesystem drivers (e.g., Windows `$UpCase` formatted at NTFS creation time vs macOS OS release vs `utf8proc` Unicode 18.0.0) may differ slightly on newly added exotic scripts; `CROSS_STRICT` errs conservatively on the safe side (broader folding).
