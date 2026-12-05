# ARCX Phase 0 第二批任务（P0-05～P0-08）工作与验证汇总

> **[v1.0.4 历史快照说明]** 本文件保留为第二批执行时的历史记录快照。注意：**本报告第 3.3 节当时初标 `P0-07` 为 `PASS`，后续在第三批与 v1.0.4 审查收口中，因宿主缺少 `en_US.UTF-8` 且插桩 TSan 保留 ZIP `mktime()` `libc` 时区缓存告警，已统一修订为 `PARTIAL`（见 [`P0_07_RISK_CLOSURE_REPORT.md`](tests/phase0/reports/P0_07_RISK_CLOSURE_REPORT.md)）**；另第 5 节的 `NOT_TESTED` 已由后续批次推进完成。当前权威状态以 [`docs/05-quality/PHASE0_RESULTS.md`](docs/05-quality/PHASE0_RESULTS.md) 为准。

> **用途：** 汇总本轮针对 ARCX Phase 0 第二批（`P0-05`～`P0-08`）所做的全部代码实现、实验设计、双编译器与 Sanitizer 实测数据、关键技术风险发现、文档回写与未完成边界，供人工及外部模型（GPT）严格独立审查。

---

## 1. 本轮执行范围与约束遵守

- **基线目录：** `/home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack`
- **前置架构决议遵循：**
  - `max_codec_memory_bytes` 严格遵循已批准的 **方案 A + C**（`libarchive` 后端诚实标为 `UNSUPPORTED` / Zstd 固定 128 MiB `LIMITED`，对要求硬限制的操作直接拒绝）；
  - `ADR-0011` 原生 Codec Backend **仅作为研究提案，本轮未开始任何正式实现**。
- **严格范围边界：** 仅执行 `P0-05`～`P0-08`；**未**启动 `P0-09`～`P0-12`，**未**开发任何正式产品功能，**未**进入 `0.1 Core Skeleton`，**未**冻结公共 C API，**未**修改系统配置（如 `/etc/locale.gen`）。
- **工程合规：** 全测试工程保持 ISO C11（`-std=c11`, `CMAKE_C_EXTENSIONS OFF`）、`CMake 4.5.1 + Ninja 1.13.2`、`-Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror` 零警告通过（GCC 16.2.1 & Clang 23.1.5）；严禁使用 `system()`、`popen()`、`archive_write_disk`、`archive_read_support_format_all()` 与库内 `setlocale()`。

---

## 2. 本轮新增与修改的文件清单

### 2.1 新增 Phase 0 验证工程（`tests/phase0/`）
- **`P0-05`（ZIP 压缩与加密能力）：**
  - `tests/phase0/p0_05_encryption/CMakeLists.txt`
  - `tests/phase0/p0_05_encryption/src/main.c`
  - `tests/phase0/p0_05_encryption/run.sh`（自动生成并交叉校验 `7z 26.06` / `zip 3.0` / `unzip 6.00` 样本）
  - `tests/phase0/p0_05_encryption/README.md`
- **`P0-06`（取消、超时与错误粒度）：**
  - `tests/phase0/p0_06_cancellation/CMakeLists.txt`
  - `tests/phase0/p0_06_cancellation/src/main.c`
  - `tests/phase0/p0_06_cancellation/run.sh`
  - `tests/phase0/p0_06_cancellation/README.md`
- **`P0-07`（Locale、路径编码与并发线程安全）：**
  - `tests/phase0/p0_07_locale/CMakeLists.txt`（支持系统 `libarchive.so` 及 `-DARCX_TSAN=ON` 链接 TSan 插桩版 `libarchive.a`）
  - `tests/phase0/p0_07_locale/src/main.c`
  - `tests/phase0/p0_07_locale/run.sh`（支持 `gcc` / `clang` / `tsan` 三种模式；`tsan` 自动从 `/tmp/libarchive-3.8.11` 编译 `-fsanitize=thread` 插桩静态库）
  - `tests/phase0/p0_07_locale/README.md`
- **`P0-08`（POSIX 安全写盘与压缩输入防护）：**
  - `tests/phase0/p0_08_posix_safety/CMakeLists.txt`（通过 `check_symbol_exists(renameat2 ...)` 探测 `_GNU_SOURCE` 下 `RENAME_NOREPLACE`）
  - `tests/phase0/p0_08_posix_safety/src/main.c`
  - `tests/phase0/p0_08_posix_safety/run.sh`（支持 `gcc` / `clang` / `asan`）
  - `tests/phase0/p0_08_posix_safety/README.md`

### 2.2 新增专项报告与原始日志（`tests/phase0/reports/`）
- **4 份核心交付报告：**
  1. `tests/phase0/reports/ZIP_COMPRESSION_ENCRYPTION_MATRIX.md`
  2. `tests/phase0/reports/CANCELLATION_AND_ERROR_VALIDATION.md`
  3. `tests/phase0/reports/LOCALE_AND_PATH_ENCODING.md`
  4. `tests/phase0/reports/POSIX_SAFE_EXTRACTION_VALIDATION.md`
- **10 份原始运行日志：**
  - `p0_05_encryption.log` / `p0_05_encryption_clang.log`
  - `p0_06_cancellation.log` / `p0_06_cancellation_clang.log`
  - `p0_07_locale.log` / `p0_07_locale_clang.log` / `p0_07_locale_tsan.log`
  - `p0_08_posix_safety.log` / `p0_08_posix_safety_clang.log` / `p0_08_posix_safety_asan.log`

### 2.3 同步更新的设计与状态文档（`docs/`）
- `docs/02-engine/CAPABILITY_MODEL.md`
- `docs/02-engine/FORMAT_SUPPORT.md`
- `docs/03-security/RESOURCE_AND_CONCURRENCY.md`
- `docs/01-architecture/ERROR_MODEL.md`
- `docs/03-security/ENCRYPTION_DESIGN.md`
- `docs/decisions/ADR-0006-libarchive-boundary.md`
- `docs/05-quality/PHASE0_RESULTS.md`
- `docs/PROJECT_STATUS.md`
- `docs/ROADMAP.md`

---

## 3. 各任务核心实测结果与关键架构发现（供 GPT 重点核验）

### 3.1 `P0-05`：ZIP 压缩与加密能力（`PASS`）
- **实测环境：** `libarchive 3.8.11`（链接 `OpenSSL 4.1.0`），GCC & Clang 结果完全一致。
- **自写自读全矩阵（20/20 组合）：** `store` / `deflate` / `zstd` / `lzma` / `xz` × `none` / `zipcrypt` / `aes128` / `aes256` 写入均返回 `ARCHIVE_OK`；seek（`archive_read_open_memory` + `support_format_zip`）与 stream（1024B 回调 + `zip_streamable`）、`add_passphrase` 与 `passphrase_callback`（`cb_calls=1`）均 64B 全一致。
- **双向第三方工具验证：**
  - 正向读取（第三方工具 -> `libarchive`）：`7z 26.06` 生成的 ZipCrypto / AES-128 / AES-256 / LZMA+AES256 与 Info-ZIP `zip 3.0` 生成的 ZipCrypto 均能正确探测并解密；
  - 反向校验（`libarchive` -> 第三方工具）：`7z 26.06 t` 对全部 15 个加密 ZIP 通过正确密码并拒绝错误密码；`unzip 6.00` **仅通过 `store+zipcrypt` 与 `deflate+zipcrypt`**，拒绝所有 AES-128/256 及 `zstd`/`lzma`/`xz` 组合（`UNSUPPORTED_OR_FAIL`）。
- **加密检测 API 时序：**
  - `archive_read_has_encrypted_entries()` 在 `archive_read_next_header()` **之前始终返回 `-1`（`DONT_KNOW`）**；之后返回 `1`（加密）或 `0`（未加密）。
  - `archive_read_format_capabilities()` 返回 `0x3`；`archive_entry_is_data_encrypted()` 返回 `1`，`archive_entry_is_metadata_encrypted()` 返回 `0`。
- **关键错误粒度坑点：**
  - 加密条目缺失密码或提供错误密码时，`archive_read_next_header()` 仍返回 `ARCHIVE_OK`；首次 `archive_read_data_block()` 返回 `ARCHIVE_FAILED`，但**缺失密码（`"Passphrase required for this entry"`）与错误密码（`"Incorrect passphrase"`）的 `archive_errno(a)` 均为 `-1`**。
  - **策略边界：** `ZipCrypto` 写入永久 `DISABLED`；首版 `0.x` 加密写入保持保守 `DISABLED`（不因 `libarchive` 技术上可写 AES 就提前开放写入承诺），严禁将缺失/错密码归为归档损坏。

### 3.2 `P0-06`：取消延迟、超时与错误粒度（`PASS`）
- **守护隔离执行机制：** `fork()` 子进程配置 `RLIMIT_CPU=15s` 与 `RLIMIT_AS=512–1024 MiB`，父进程通过 `waitpid(..., WNOHANG)` 轮询 + 超时 `SIGKILL` 看门狗保护。*（注：实测若在 `512 MiB` 地址空间子进程内同时构建 16 MiB 默认 preset-6 XZ 样本，会触发 `liblzma` 初始化 `Cannot allocate memory`，因此正式测试中夹具在父进程预先构造，子进程只测解压与错误解析，纯净反映解压资源上限。）*
- **高膨胀炸弹与取消检查点关键结论（GCC / Clang）：**
  - `128 MiB` 全零 Zstd 炸弹压缩仅 `4,184 B`、XZ 炸弹仅 `19,708 B`。若仅在 `read_callback`（4 KB 块）检查取消信号（`cb_only`），Zstd 炸弹仅触发 `cb=2` 次回调即解码 **`131,464,704 B`**（触发后延迟 `17.84–20.99 ms`），XZ 炸弹解码 **`27,196,928 B`**（延迟 **`51.03–51.26 ms`**）。
  - 在 `archive_read_data_block()` 外层循环同步检查 `<stdatomic.h>` `cancel_flag`（`with_outer`）后，XZ 炸弹触发后延迟立即压低至 **`0.04–0.10 ms`**（仅解码 `3.01–3.08 MB`）。
  - 预取消 `archive_read_next_header()` 场景耗时 `0.01–0.02 ms`，`open=ARCHIVE_FATAL`, `errno=125` (`ECANCELED`)。
- **`archive_errno()` 覆写缺陷（关键！）：**
  - 当 `read_callback` 已显式调用 `archive_set_error(a, ECANCELED/ETIMEDOUT, ...)` 返回 `-1` 时，`libarchive` 的 `tar`/`zip` 层会在向上传播错误时将其**覆写为 `errno=-1`（`"Truncated tar archive detected while reading data"`）或 `errno=134`（`"Truncated ZIP file body"`）**。
  - **结论：** ARCX 必须以自身上下文的原子 `cancel` / `deadline` 状态为最高优先级判定依据，绝不能在 `libarchive` 返回后反查 `archive_errno(a)` 来区分“取消/超时”与“截断损坏”。
- **错误粒度与 `.tar.gz` 末尾 CRC 盲区：**
  - `crc_corrupt_zip` 与 `unknown_method99_zip` 返回单条目 `ARCHIVE_FAILED`（前者 `errno=-1`，后者 `errno=134`）；截断与 `zstd`/`xz` 损坏多返回 `ARCHIVE_FATAL`（`errno=-1`）。
  - **`.tar.gz` 末尾 CRC32 损坏（`crc_trailer_corrupt_tar_gz`）返回 `open=OK hdr=OK blk=ARCHIVE_EOF hdr2=ARCHIVE_EOF errno=0`**！原因在于 `tar` 读到内部 1024 字节全零块即结束归档，未强制 `gzip` 消费最后 8 字节 CRC32+ISIZE trailer。`test`/`verify` 严格模式必须显式排空外层过滤器字节流。

### 3.3 `P0-07`：Locale、路径编码与 TSan 并发验证（`PASS`，含 2 项重要缺陷暴露）
- **宿主可用 Locale（`locale -a`）：** `C`、`C.utf8`、`POSIX`（`en_US.UTF-8` 未在容器生成，`setlocale(LC_ALL, "en_US.UTF-8")` 返回 `NULL`，未擅自改动系统配置并已在矩阵如实标明未测）。
- **发现上游 `libarchive 3.8.11` 崩溃 BUG（`SIGSEGV`）：**
  - 在 `(none)` / `C` / `POSIX`（`CODESET=ANSI_X3.4-1968`）下，即使显式设置 `hdrcharset=UTF-8`，只要使用 `archive_entry_update_pathname_utf8()` 向 `pax` 写入任何非 ASCII UTF-8 路径（中文、Emoji、NFC/NFD），或在 `C.utf8` + `pax` + `hdrcharset=BINARY` 下对原始非 UTF-8 字节使用 `update_pathname_utf8()`，`archive_write_header()` 均会触发 **`SIGSEGV`（`signal=11`）**。
  - ASan / TSan 栈回溯与源码核查（`archive_write_set_format_pax.c:338,1172`）确认：PAX 写入路径无条件执行 `archive_strcpy(&entry_name, archive_entry_pathname(entry_main))` 与 `add_pax_attr(..., path)`，在 `archive_entry_pathname()` 无法转换到 `LC_CTYPE` 而返回 `NULL` 时直接对 `NULL` 调用 `strlen()` 崩溃。
  - 反之，若通过 `archive_entry_set_pathname()` + `hdrcharset=BINARY` 写入 PAX，在 `C` locale 下 `wh=0`、无崩溃且字节 `mbs=EXACT` 原样往返（`pathname_utf8()` 安全返回 `NULL`）。
- **NFD -> NFC 自动转换边界：** `C.utf8` 下启用 UTF-8 路径读写时，`libarchive`（`archive_string.c:1078` `SCONV_NORMALIZATION_C`）会自动把 `cafe\xCC\x81`（NFD）规范化为 `caf\xC3\xA9`（NFC），导致 `mbs=DIFF`、`u8=DIFF`；仅 `pax` + `hdrcharset=BINARY` + `set_pathname` 可原样保留 NFD。`zip` 对 `hdrcharset=BINARY` 返回 `opt=-30`（不支持）。
- **并发与插桩 TSan 验证（`/tmp/libarchive-3.8.11-tsan-build/libarchive/libarchive.a`）：**
  - 8 线程 × 125 次 × 2 组（`initial_C_ascii` 与 `C.utf8_nonascii`）共 **2,000 次独立句柄并发读写全部 `failures=0`**（全程无并发 `setlocale()`）。
  - TSan 下 `pax`/`tar`/`gzip`/`zstd` 路径 **0 数据竞争**；ZIP 读写阶段因 [archive_time.c:80,102](file:///tmp/libarchive-3.8.11/libarchive/archive_time.c#L80-L102) 调用 POSIX `mktime()` / `localtime_r()`，在未插桩 `libc.so.6` 全局时区缓存（`__tzstring` `free`/`strdup`）上产生 3 条 TSan 告警（报告本身退出码 66，已完整保存在 `p0_07_locale_tsan.log`，2,000 次功能往返 `failures=0`）。由此明确规范约束：**运行期禁止并发修改 `LC_CTYPE` 或 `TZ` 环境变量**。

### 3.4 `P0-08`：POSIX 安全文件操作原型（`PASS`）
- **实现架构：** 全程零 `archive_write_disk()`、零字符串路径 `open()`，全部通过堆分配组件栈（非递归）与 `openat`、`mkdirat`、`fstatat(..., AT_SYMLINK_NOFOLLOW)`、`unlinkat(..., AT_REMOVEDIR)`、`renameat2(..., RENAME_NOREPLACE)`（CMake 探测 `HAVE_RENAMEAT2=1`）+ `O_NOFOLLOW | O_DIRECTORY | O_EXCL | O_CLOEXEC` 执行。
- **全部 10 类攻击 + 深度 + 权限验证（GCC / Clang / ASan+UBSan 全通过）：**
  - `../outside.txt`、`/etc/passwd`、`a/../../outside.txt`、`a\..\outside.txt`、`../outside` 硬链接 -> `ERR_TRAVERSAL`
  - 归档内 symlink（`AE_IFLNK`）与预植 OS symlink 穿透写（`planted_sym/pwn.txt`）-> `ERR_SYMLINK_FORBIDDEN` *(实测发现 Linux `openat(O_DIRECTORY | O_NOFOLLOW)` 遇 symlink 会先报 `ENOTDIR`；阻断后用只读 `fstatat(AT_SYMLINK_NOFOLLOW)` 精准判别并避免错标为普通冲突)*
  - 嵌入 `\0` 字节 -> `ERR_INVALID_PATH`；70 层嵌套超限 -> `ERR_LIMIT`（合法 33 层深路径非递归栈通过 `ARCX_OK`）
  - 重复条目与文件/目录碰撞 -> `ERR_CONFLICT`；FIFO 特殊文件 -> `ERR_UNSAFE_FILETYPE`；`06755` SUID/SGID 文件剥离至 `0755`（经 `fstat(out_fd)` 实测校验）
- **Staging & 压缩输入防护：** Mode A（新目录）原子重命名发布及中途失败完整清理回滚（`stage_cleaned=1 dest_absent=1`）、Mode B（已有目录）`RENAME_NOREPLACE` 防覆盖与目标符号链接拒绝均通过；压缩输入 `(st_dev, st_ino)` 自排除、读取期追加扩增（`ERR_CONCURRENT_MOD`）与读取期截断（`ERR_TRUNCATED`）全部准确检出，ASan+UBSan 0 错误 0 泄漏。

---

## 4. 可独立复现与检验命令

```bash
cd /home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack

# P0-05
./tests/phase0/p0_05_encryption/run.sh gcc
./tests/phase0/p0_05_encryption/run.sh clang

# P0-06
./tests/phase0/p0_06_cancellation/run.sh gcc
./tests/phase0/p0_06_cancellation/run.sh clang

# P0-07 (注意 tsan 模式会真实报出 libc mktime/tzset 的 3 条 data race 告警，退出码 66)
./tests/phase0/p0_07_locale/run.sh gcc
./tests/phase0/p0_07_locale/run.sh clang
./tests/phase0/p0_07_locale/run.sh tsan

# P0-08
./tests/phase0/p0_08_posix_safety/run.sh gcc
./tests/phase0/p0_08_posix_safety/run.sh clang
./tests/phase0/p0_08_posix_safety/run.sh asan
```

---

## 5. 未完成项与下一步建议供审查确认

1. **当前未测项（`NOT_TESTED`）：** `P0-09`（Windows 文件操作/长路径/reparse point，需 Windows 环境）、`P0-10`（跨平台 NFC/NFD 与大小写路径碰撞引擎原型）、`P0-11`（C11/C++17 ABI 与导出宏最小原型）、`P0-12`（全局 ASan/UBSan/clang-tidy 基线流水线）；另宿主缺少 `en_US.UTF-8` locale 尚未测试（当前已用 `C.utf8` 验证 `UTF-8` CODESET 行为）。
2. **请外部审查重点核查：**
   - 是否赞同在 `ERROR_MODEL.md` 与 `ADR-0006` 中增加 `.tar.gz` 末尾 CRC32 校验强制排空外层流策略（针对 `test`/`verify` 及严格解压模式）；
   - 对 `libarchive 3.8.11` PAX `"C"` locale `SIGSEGV` 缺陷，ARCX `libarchive` 适配器是否确定采用“写入前校验 `nl_langinfo(CODESET)`，非 UTF-8 环境下禁止对 PAX 调用 `update_pathname_utf8`，按策略转 `hdrcharset=BINARY` 或拒绝”方案；
   - 是否批准下一步在 Linux 上先推进 **`P0-10`、`P0-11`、`P0-12`**（`P0-09` 标注需 Windows CI/主机环境）。
