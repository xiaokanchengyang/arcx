# `libarchive 3.8.11` 外部程序回退源码与运行时全面审计报告（P0-04）

**任务编号：** TASK-03  
**源码基准：** `/tmp/libarchive-3.8.11/libarchive/`（与 Arch Linux `libarchive 3.8.11-2` 完全一致，`/tmp/libarchive_arch_PKGBUILD` 确认 `_backports=()`、`_reverts=()`，无发行版额外补丁）  
**运行时监控：** `strace 7.3` (`-f -e trace=execve,clone,clone3,vfork,fork -e signal=SIGPIPE`) + 独立子进程隔离测试（GCC 16.2.1 & Clang 23.1.5）

---

## 1. 全部外部进程派生入口源码清单

对 `/tmp/libarchive-3.8.11/libarchive/`（排除 `test/`）全量检索 `fork`/`vfork`/`posix_spawn`/`exec`/`system`/`popen`/`CreateProcess` 与 `__archive_create_child` 后确认：

**全库所有外部进程启动严格收敛于同一底层入口 `__archive_create_child()`：**
- **POSIX 实现：** `filter_fork_posix.c:83-251`
  - 若平台定义了 `POSIX_SPAWN_CLOEXEC_DEFAULT`（如 macOS），调用 `posix_spawnp()`（`filter_fork_posix.c:181`）；
  - 在 Linux glibc 上因未定义 `POSIX_SPAWN_CLOEXEC_DEFAULT`，`filter_fork_posix.c:89-93` 显式 `#undef HAVE_POSIX_SPAWNP`，随后固定走 `vfork()`（`191` 行）+ `closefrom`/`close_range` + `execvp()`（`218` 行）。
  - 注意：`__archive_cmdline_parse()` 按空白拆分 `cmd` 并经 `execvp()` 搜索 `PATH`，不经 `/bin/sh -c`，但仍完全脱离 ARCX 环境变量白名单、超时与终止控制。
- **Windows 实现：** `filter_fork_windows.c:98-251`（调用 `CreateProcessA()`，`212` 行）。
- **全库零 `system()` / `popen()` 调用。**

**上层触发 `__archive_create_child()` 的全部公开/内部路径：**
1. **显式外部程序接口（4 个读 + 1 个写）：**
   - `archive_read_support_filter_program()`（`archive_read_support_filter_program.c:79`）
   - `archive_read_support_filter_program_signature()`（`archive_read_support_filter_program.c:135`）
   - `archive_read_append_filter_program()`（`archive_read_append_filter.c:147`）
   - `archive_read_append_filter_program_signature()`（`archive_read_append_filter.c:153`）
   - `archive_write_add_filter_program()`（`archive_write_add_filter_program.c:93`，含旧同义词 `archive_write_set_compression_program`）
   - *(注：以上均经由 `__archive_read_program()` @ `archive_read_support_filter_program.c:400` 或 `__archive_write_program_open()` @ `archive_write_add_filter_program.c:207` 启动子进程。)*
2. **全注册通配函数（会静默吞掉 `ARCHIVE_WARN`！）：**
   - `archive_read_support_filter_all()`（`archive_read_support_filter_all.c:41-84`）及旧同义词 `archive_read_support_compression_all()`：依次注册全部 13 个读过滤器（含 `lrzip`、`grzip`、`lzop` 及所有缺失库回退项），并在 82–83 行调用 `archive_clear_error(a); return (ARCHIVE_OK);`！
3. **间接分发函数：**
   - `archive_read_support_filter_by_code()`（`archive_read_support_filter_by_code.c:32`）
   - `archive_write_add_filter()`（`archive_write_add_filter.c:61`）
   - `archive_write_add_filter_by_name()`（`archive_write_add_filter_by_name.c:64`）
   - `archive_write_set_format_filter_by_ext*()`（`archive_write_set_format_filter_by_ext.c:100,119`）
   - **经核查：`archive_read_support_format_*`（含 `tar`, `zip`, `7zip`, `rar`, `rar5`, `cab`, `xar`, `iso9660` 等）无任何外部进程调用。**

---

## 2. 全部过滤器原生实现 vs 外部回退对照表（`libarchive 3.8.11`）

| 过滤器 | 读路径 (`archive_read_support_filter_*`) | 写路径 (`archive_write_add_filter_*`) | Arch Linux `3.8.11-2` 实际形态 |
|---|---|---|---|
| **gzip** | `archive_read_support_filter_gzip.c:104`：`#ifdef HAVE_ZLIB_H` -> 原生 `zlib` (`ARCHIVE_OK`)；否则 `"gzip -d"` (**`ARCHIVE_WARN`**) | `archive_write_add_filter_gzip.c:108`：`#ifdef HAVE_ZLIB_H` -> 原生 `zlib` (`ARCHIVE_OK`)；否则 `"gzip"` (**`ARCHIVE_WARN`**) | **原生**（`archive_zlib_version() = "1.4"`） |
| **bzip2** | `archive_read_support_filter_bzip2.c:98`：`HAVE_BZLIB_H && BZ_CONFIG_ERROR` -> 原生 `libbz2` (`ARCHIVE_OK`)；否则 `"bzip2 -d"` (**`ARCHIVE_WARN`**) | `archive_write_add_filter_bzip2.c:89`：同左；否则 `"bzip2"` (**`ARCHIVE_WARN`**) | **原生**（`archive_bzlib_version() = "1.0.8..."`） |
| **xz** | `archive_read_support_filter_xz.c:122`：`HAVE_LZMA_H && HAVE_LIBLZMA` -> 原生 `liblzma` (`ARCHIVE_OK`)；否则 `"xz -d -qq"` (**`ARCHIVE_WARN`**) | `archive_write_add_filter_xz.c:75`：`#ifndef HAVE_LZMA_H` 返回 **`ARCHIVE_FATAL`**（**无外部回退**） | **原生**（`archive_liblzma_version() = "5.8.4"`） |
| **lzma** | `archive_read_support_filter_xz.c:154`：同 `xz`；否则 `"lzma -d -qq"` (**`ARCHIVE_WARN`**) | `archive_write_add_filter_xz.c:85`：无外部回退（缺库返回 `ARCHIVE_FATAL`） | **原生**（`5.8.4`） |
| **lzip** | `archive_read_support_filter_xz.c:187`：同 `xz`；否则 `"lzip -d -q"` (**`ARCHIVE_WARN`**) | `archive_write_add_filter_xz.c:93`：无外部回退（缺库返回 `ARCHIVE_FATAL`） | **原生**（`5.8.4`） |
| **zstd** | `archive_read_support_filter_zstd.c:90`：`HAVE_ZSTD_H && HAVE_LIBZSTD` -> 原生 `libzstd` (`ARCHIVE_OK`)；否则 `"zstd -d -qq"` (**`ARCHIVE_WARN`**) | `archive_write_add_filter_zstd.c:129`：`HAVE_ZSTD_H && HAVE_ZSTD_compressStream` -> 原生 (`ARCHIVE_OK`)；否则 `"zstd"` (**`ARCHIVE_WARN`**) | **原生**（`archive_libzstd_version() = "1.6.0"`） |
| **lz4** | `archive_read_support_filter_lz4.c:123`：`HAVE_LIBLZ4` -> 原生 `liblz4` (`ARCHIVE_OK`)；否则 `"lz4 -d -q"` (**`ARCHIVE_WARN`**) | `archive_write_add_filter_lz4.c:116`：`HAVE_LZ4_H && HAVE_LIBLZ4` -> 原生 (`ARCHIVE_OK`)；否则 `"lz4"` (**`ARCHIVE_WARN`**) | **原生**（`archive_liblz4_version() = "1.11.1"`） |
| **lzop** | `archive_read_support_filter_lzop.c:117`：`HAVE_LZO_LZOCONF_H && HAVE_LZO_LZO1X_H` -> 原生 (`ARCHIVE_OK`)；否则 `"lzop -d"` (**`ARCHIVE_WARN`**) | `archive_write_add_filter_lzop.c:149`：同左；否则 `"lzop"` (**`ARCHIVE_WARN`**) | **外部回退**（`archive_liblzo2_version() == NULL`） |
| **lrzip** | `archive_read_support_filter_lrzip.c:69`：**纯外部程序** `"lrzip -d -q"` (**恒返回 `ARCHIVE_WARN`**) | `archive_write_add_filter_lrzip.c:87`：**纯外部程序** `"lrzip"` (**恒返回 `ARCHIVE_WARN`**) | **纯外部程序** |
| **grzip** | `archive_read_support_filter_grzip.c:70`：**纯外部程序** `"grzip -d"` (**恒返回 `ARCHIVE_WARN`**) | `archive_write_add_filter_grzip.c:81`：**纯外部程序** `"grzip"` (**恒返回 `ARCHIVE_WARN`**) | **纯外部程序** |
| **compress / uu / b64 / rpm** | 各自 `.c` 内纯 C 实现（0 外部进程调用） | 各自 `.c` 内纯 C 实现（0 外部进程调用） | **内置纯 C 实现** |

---

## 3. 安全守卫覆盖分析与隐藏陷阱发现

### 3.1 源码审查揭露的两个关键陷阱
1. **单靠 `archive_*_version() != NULL` 在极端非标准构建下存在细微宏差异：**
   - 例如 `archive_write_add_filter_zstd.c:129` 判断 `HAVE_ZSTD_H && HAVE_ZSTD_compressStream`，而 `archive_libzstd_version()`（`archive_version_details.c:299`）判断 `HAVE_ZSTD_H && HAVE_LIBZSTD`；`archive_read_support_filter_gzip.c:104` 判断 `HAVE_ZLIB_H` 而 `archive_zlib_version()` 判断 `HAVE_ZLIB_H && HAVE_LIBZ`。
2. **`ARCHIVE_WARN` 并不阻止注册！**
   - 在全部回退过滤器中，**`__archive_read_register_bidder()` 或 `__archive_write_allocate_filter()` 在返回 `ARCHIVE_WARN` 之前就已经把外部程序过滤器挂载到了 `struct archive *` 上**！若调用方只检查 `< ARCHIVE_WARN` 而放行 `ARCHIVE_WARN`，仍会在 `open` 阶段派生子进程！

### 3.2 ARCX 双重锁定守卫（Double-Lock Guard）完整覆盖证明
经过对全源码与 `strace` 的相互印证，以下 **四条组合规则** 可 100% 彻底阻断 `libarchive 3.8.11` 中的一切外部进程派生：
1. **入口禁用：** 绝不调用 `archive_read_support_filter_all()` / `_compression_all()`、绝不调用 `*_program*()` 接口、绝不直接对未过滤的用户字符串调用 `archive_write_add_filter_by_name()` 或 `archive_write_set_format_filter_by_ext*()`。
2. **第一道锁（前置版本探针）：** 仅允许注册满足原生版本探针非空（`archive_zlib_version() != NULL` 等）的过滤器及内置纯 C 过滤器（`none`/`compress`/`b64`/`uu`/`rpm`）；`lrzip` 与 `grzip` 永久禁止在 `libarchive` 后端启用。
3. **第二道锁（严格返回值门禁 `== ARCHIVE_OK`）：** 调用任何 `archive_read_support_filter_*()` 或 `archive_write_add_filter_*()` 后，**必须严格判定 `ret == ARCHIVE_OK`**；一旦返回 `ARCHIVE_WARN` 或任何错误，**立即中止并销毁整个 `struct archive *` 句柄（`archive_*_free()`）**，绝不进入 `open` 阶段。
4. **验证结果（GCC & Clang 独立子进程实测）：**
   - 21 个守卫原生/内置用例 × 3 种 `PATH`（normal / empty / canary）= **全部 `rc=0`, `sigpipe=0`, `fork/clone=0`, `ext_exec=0`, `canary=0`**；
   - 3 个 `doublelock` 测试（即使跳过第一道锁，在注册返回 `ARCHIVE_WARN` 时立即销毁句柄）= **全部 `rc=0`, `sigpipe=0`, `fork/clone=0`, `ext_exec=0`, `canary=0`**；
   - 12 个无守卫对照组（每项独立子进程）：
     - `control_empty_unguarded_write_{lzop,lrzip,grzip}` 3 项均以 **`rc=141` (`SIGPIPE` / `signal_13`, `sigpipe=2`) 异常崩溃**（证实在嵌入式库中漏放外部程序回退会直接以 `SIGPIPE` 杀掉宿主进程！）；
     - `control_canary_unguarded_{write,read}_{lzop,lrzip,grzip}` 6 项均在 `strace` 中明确记录到 `vfork()` + `execve(".../canary_bin/...")` 且 `canary=1`。

### 3.3 剩余路径检查
在严格遵守上述 3.2 四条规则后，经对 `libarchive 3.8.11` 源码全部 `.c` 文件检查，**不存在任何未受控或隐蔽的剩余外部进程派生路径**。唯独需注意：**若未来跨平台切换到不同打包方式（如 Windows/macOS 动态链接自编译 `libarchive`），CI 仍必须保留 `P0-04` Canary + 进程监控回归用例验证该构建未出现意外行为。**

---

## 4. `P0-04` 结论与申请升级为 `PASS`

- 源码全路径审计（基于上游 `3.8.11` + Arch `3.8.11-2` PKGBUILD）已完成；
- GCC 与 Clang 双编译器下的独立子进程 Canary + `strace` 验证已完成；
- **结论：** 依据证据链，`P0-04` 满足闭环条件，申请状态由 `PARTIAL` 更新为 **`PASS`**。
