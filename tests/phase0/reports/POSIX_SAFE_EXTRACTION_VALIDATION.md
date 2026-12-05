# P0-08 POSIX Safe Extraction & Compression Input Validation

- **Validation Target:** Custom ARCX POSIX directory-handle-relative safe extraction prototype (zero `archive_write_disk()`) + compression-side file descriptor guards
- **Tooling:** GCC 16.2.1 (`-std=c11 -Werror`), Clang 23.1.5 (`-std=c11 -Werror`), Clang ASan+UBSan (`-fsanitize=address,undefined -g -O1`)
- **Source & Harness:** [CMakeLists.txt](file:///home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack/tests/phase0/p0_08_posix_safety/CMakeLists.txt), [main.c](file:///home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack/tests/phase0/p0_08_posix_safety/src/main.c), [run.sh](file:///home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack/tests/phase0/p0_08_posix_safety/run.sh)
- **Raw Logs:** [p0_08_posix_safety.log](file:///home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack/tests/phase0/reports/p0_08_posix_safety.log) (GCC), [p0_08_posix_safety_clang.log](file:///home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack/tests/phase0/reports/p0_08_posix_safety_clang.log) (Clang), [p0_08_posix_safety_asan.log](file:///home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack/tests/phase0/reports/p0_08_posix_safety_asan.log) (ASan+UBSan)

---

## 1. Syscall Architecture Verified

- **Exclusively `dirfd`-relative operations:** `openat()`, `mkdirat()`, `fstatat(..., AT_SYMLINK_NOFOLLOW)`, `unlinkat(..., AT_REMOVEDIR)`, `renameat()`, `renameat2(..., RENAME_NOREPLACE)`, `fchmod()`, `fstat()`.
- **Mandatory open flags:** `O_NOFOLLOW | O_DIRECTORY | O_CLOEXEC` for directory step traversal; `O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC` for leaf creation. Zero string-path `open()`/`fopen()` calls after validation (eliminating TOCTOU between path validation and open).
- **Iterative heap-allocated stack:** Both path traversal (`path_comp_vec_t`) and rollback tree deletion (`rm_tree_at` explicit `rm_frame_t` stack) are non-recursive on stack depth, tested cleanly at depth `33` (`valid_deep_heap_stack_33 -> ARCX_OK`) while enforcing `ARCX_MAX_COMPONENTS=64` (`08_excessive_depth_70 -> ERR_LIMIT`).
- **Observed Linux kernel behavior:** Calling `openat(cur_fd, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC)` on a symlink returns `ENOTDIR` on Linux rather than `ELOOP` when the link target is non-directory/broken; safely classifying with `fstatat(cur_fd, name, &st, AT_SYMLINK_NOFOLLOW)` *after* `openat` rejection restores precise `ERR_SYMLINK_FORBIDDEN` vs `ERR_CONFLICT` without re-enabling symlink traversal.

---

## 2. Extraction Attack Matrix (All 10 Mandatory Attack Scenarios)

Results identical across GCC, Clang, and Clang ASan+UBSan (0 warnings, 0 sanitizer errors, 0 leaks):

| ID | Attack / Control Scenario | Result | Applied Mode | Security Invariant |
|---|---|---|---|---|
| Control | Normal relative file (`0644`) | `ARCX_OK` | `0644` | Extracted strictly inside staging `dirfd` |
| `01` | `../outside.txt` (relative parent traversal) | `ERR_TRAVERSAL` | `N/A` | Rejected before filesystem syscall |
| `02` | `/etc/passwd` (absolute path) | `ERR_TRAVERSAL` | `N/A` | Rejected before filesystem syscall |
| `03` | `a/../../outside.txt` (embedded `..` escape) | `ERR_TRAVERSAL` | `N/A` | Rejected by strict component parser |
| `04a` | Symlink entry in archive (`AE_IFLNK -> /etc/passwd`) | `ERR_SYMLINK_FORBIDDEN` | `N/A` | Strict mode forbids symlink creation |
| `04b` | Write through pre-planted OS symlink (`planted_sym/pwn.txt`) | `ERR_SYMLINK_FORBIDDEN` | `N/A` | Blocked at kernel by `O_DIRECTORY \| O_NOFOLLOW` |
| `05` | Hardlink pointing outside destination (`../outside`) | `ERR_TRAVERSAL` | `N/A` | Rejected target escape & hardlink policy |
| `06` | Windows backslash path (`a\..\outside.txt`) | `ERR_TRAVERSAL` | `N/A` | Backslash rejected cleanly across POSIX/Win |
| `07` | Embedded NUL byte (`dir/evil\0hidden.txt`) | `ERR_INVALID_PATH` | `N/A` | `memchr(..., '\0', len)` / length guard rejects |
| `08` | Excessive nesting (`70` components > limit `64`) | `ERR_LIMIT` | `N/A` | Bounded component vector prevents exhaustion |
| `09a` | Duplicate path (`existing.txt` created twice) | `ERR_CONFLICT` | `N/A` | Blocked by `fstatat` + kernel `O_CREAT \| O_EXCL` |
| `09b` | File-vs-directory collision (`existing.txt/sub.txt`) | `ERR_CONFLICT` | `N/A` | Blocked cleanly at `existing.txt` step |
| `10a` | Special file (`AE_IFIFO`) | `ERR_UNSAFE_FILETYPE` | `N/A` | Only `AE_IFREG` / `AE_IFDIR` permitted |
| `10b` | SetUID / SetGID file (`06755`) | `ARCX_OK` | **`0755`** | `06000` (`S_ISUID\|S_ISGID`) stripped & verified via `fstat(fd)` |
| Deep | Valid 33-level nested path via heap stack | `ARCX_OK` | `0644` | Zero call-stack recursion proportional to depth |

---

## 3. Staging, Commit (Mode A / Mode B) & `renameat2(RENAME_NOREPLACE)`

- **`renameat2(..., RENAME_NOREPLACE)` Availability:** Present and functional on host Linux (`_GNU_SOURCE`, `check_symbol_exists` = `HAVE_RENAMEAT2=1`). Note for portability: `_GNU_SOURCE` or explicit Linux `<linux/fs.h>`/`syscall(SYS_renameat2)` guard is needed on Linux, with POSIX `fstatat(AT_SYMLINK_NOFOLLOW)` + `renameat` fallback documented for non-Linux targets (noting `fstatat` + `renameat` is NOT race-free against external same-time directory writers outside staging).
- **Mode A (New Target Directory):** `stage` extracted safely -> `commit_mode_a` (`renameat2` with `RENAME_NOREPLACE`) atomically publishes `dest_a` (`ARCX_OK`, file verified readable).
- **Mode A Rollback:** Mid-archive traversal failure cleanly invokes non-recursive `rm_tree_at(sandbox_fd, ".stage_fail")` -> `stage_cleaned=1`, `dest_absent=1` (zero partial target footprint).
- **Mode B (Existing Target Directory Leaf Commit):**
  - Fresh file -> `ARCX_OK`
  - Conflicting regular file (`keep.txt`) -> `ERR_CONFLICT` (`keep.txt` untouched)
  - Pre-existing target symlink (`sym_target`) -> `ERR_SYMLINK_FORBIDDEN`

---

## 4. Compression-Side Input Safety

- **Output file self-exclusion:** Matching `(st_dev, st_ino)` between `fstat(src_fd)` and `fstat(out_fd)` (`dev=2096`) cleanly detected and skipped (`ERR_CONFLICT`).
- **Mid-write source file growth:** Opening with `O_RDONLY | O_NOFOLLOW | O_CLOEXEC`, streaming `st_before.st_size` bytes, and re-checking EOF + `fstat(fd)` size detected appended bytes (`ERR_CONCURRENT_MOD`).
- **Mid-write source file truncation:** Short `read()` (`0` before `expected` remaining reaches `0`) cleanly detected (`ERR_TRUNCATED`) instead of silently writing short TAR/PAX blocks.
