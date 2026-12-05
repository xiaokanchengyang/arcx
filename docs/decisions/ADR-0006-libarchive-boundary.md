# ADR-0006：libarchive 职责边界（仅作编解码器）

- 状态：Accepted (`DECIDED`，Linux 端 `P0-01`–`P0-08`、`P0-10`–`P0-12` 及 Windows 11 NTFS `P0-09`/`P0-11` DLL 已完成原型验证)
- 日期：2026-12-04

## 背景

`ADR-0002` 将 `libarchive` 定为首选归档后端，但 v1.0.0 未划清它与 ARCX `Security Layer`、`Platform Layer` 的职责界面。`libarchive` 自带 `archive_write_disk`、`archive_read_disk` 与外部程序过滤器机制，若直接使用会破坏 ARCX 的安全模型和平台进程约束。

## 问题

1. 解压写盘与压缩读盘由 `libarchive` 还是 ARCX 负责？
2. 如何防止 `libarchive` 开启冷门格式导致解析器攻击面膨胀？
3. 如何防止 `libarchive` 在库内部绕过 ARCX 进程层调用外部命令？

## 备选方案

- **方案 A：** 使用 `archive_read` + `archive_write_disk` 配合 `ARCHIVE_EXTRACT_*` 标志直接写盘。  
  *否定理由：* `archive_write_disk` 基于路径而非调用方管理的目录句柄与整包 Staging 工作，无法提供跨条目 NFC/NFD 碰撞检测、全局字节/稀疏配额、Mode A/B 分级提交与统一回滚语义。
- **方案 B（选定）：** 严格将 `libarchive` 限制为“字节流 <-> 归档条目元数据/数据块”编解码器，磁盘遍历与写入全部由 ARCX 自研实现。

## 最终决定（`DECIDED`）

1. **禁止使用 `archive_write_disk` 与 `archive_read_extract*`：** 解压时仅调用 `archive_read_next_header()` / `archive_read_data_block()` 读取内容，由 ARCX `Security Layer + Platform Layer` 写盘。
2. **禁止使用 `archive_read_disk` 隐式目录遍历：** 压缩时由 ARCX 自研物理遍历与 TOCTOU/`st_dev`+`st_ino` 防护，再构造 `archive_entry` 写入。
3. **禁止调用 `archive_read_support_format_all()`：** 对不可信归档默认仅注册 Tier-1 审计白名单格式。
4. **禁止 `*_program` 外部过滤器回退：** 绝不调用 `archive_*_program()`；仅在探测确认原生压缩库已链接时注册对应过滤器（`P0-04` 验证）。

## 代价

ARCX 必须自行在 POSIX 与 Windows 上实现安全的目录步进、文件创建、基础权限裁剪、时间戳恢复与（未来）稀疏/硬链接写盘逻辑，增加了 `platform/` 与 `security/` 层的代码量与测试负担。

## Phase 0（第一至三批）验证结论与架构更新

1. **外部回退阻断已闭环（`P0-04` `PASS`）：**  
   经 `libarchive 3.8.11` 全源码审计与 GCC/Clang 独立子进程 `strace` 证实，所有外部命令入口唯一收敛于 `__archive_create_child()`；全部回退过滤器在注册时先挂载 bidder/filter 再返回 `ARCHIVE_WARN`，而 `archive_read_support_filter_all()` 会吞掉警告。因此必须实施**双锁守卫**：1) 禁用 `*_program`、`filter_all`、`by_name`、`by_ext` 及 `lrzip`/`grzip`；2) 前置核查 `archive_*_version() != NULL`；3) 注册调用严格要求 `== ARCHIVE_OK`，一旦出现 `ARCHIVE_WARN` 立即销毁句柄。实测 24 项守卫用例实现 0 次子进程派生、0 `SIGPIPE`。
2. **`max_codec_memory_bytes` 解压限制缺口（`P0-03` 与源码审计已证实，采用策略 A + C）：**  
   `archive_read_set_filter_option()` 在 `3.8.11` 为空桩函数，且 `XZ`/`LZMA` 硬编码 `LZMA_MEMLIMIT = UINT64_MAX`、`Zstd` 不可从库外下调默认 128 MiB 窗口。当前方案：
   - **已采纳（A + C）：** 在 `libarchive` 后端诚实标为 `UNSUPPORTED`（`zstd` 为固定 128 MiB `LIMITED`），当调用方要求硬性 `Codec Memory Limit` 时**直接拒绝执行**（不静默降级）。
   - **暂缓：** `ADR-0011` 原生 Codec Backend 仅作研究提案，本阶段不批准实施。
3. **流式边界（`P0-02` 已证实）：**  
   `7zip` 非 seek `stream_read` 为 `UNSUPPORTED`（`Seek error`）；`zip_streamable` 在 Data Descriptor 模式下头部 `archive_entry_size_is_set()==0`，流式解压必须按实际解码流出字节做实时配额计数。
4. **第二批验证与风险收口结论（`P0-05`、`P0-06`、`P0-08` `PASS`；`P0-07` `PARTIAL`）：**
   - **ZIP 加密与探测（`P0-05`）：** WinZip AES-128/256 读写（Store/Deflate/Zstd/LZMA/XZ）及 `7z 26.06` 互操作正常，`unzip 6.00` 拒绝 AES 及 modern codecs；`archive_read_has_encrypted_entries()` 在 `next_header()` 前固定返回 `-1`，缺失密码与错误密码均返回 `ARCHIVE_FAILED` + **`errno=-1`**。`ZipCrypto` 写入永久 `DISABLED`，首版加密写入保守保持 `DISABLED`。
   - **取消、超时与 `.tar.gz` 完整性（`P0-06` + `TASK-01`）：** 128 MiB 全零炸弹验证必须在每轮 `archive_read_data_block()` 外层与 `read_callback` 双点检查原子取消标志（XZ 炸弹延迟从 `51.26 ms` 降至 `0.10 ms`）；`libarchive` 会覆写被中止时的 `archive_errno()` 为 `-1`/`134`，故须以 ARCX 外部状态为准。**`TASK-01` 源码审计确认** `archive_read_support_filter_gzip.c:365,426` 使用原始 DEFLATE `-15` 且留有 `/* XXX TODO: Verify the length and CRC. */`，即使 `tar:read_concatenated_archives=1` 仍无法发现 gzip CRC32/ISIZE 篡改；因此严格校验与 `test`/`verify` 必须经过 ARCX 单遍 `zlib(15+16)` 旁路校验 + 物理 EOF 排空。
   - **Locale、PAX 防护与 TZ 并发约束（`P0-07` + `TASK-02`/`TASK-03` `PARTIAL`）：** `"C"`/`"POSIX"` locale 下调用 `archive_entry_update_pathname_utf8()` 写入非 ASCII PAX 会触发 `libarchive 3.8.11` `SIGSEGV`（`archive_write_set_format_pax.c:338,1172`）。`TASK-02` 已验证只读 `nl_langinfo(CODESET)` + UTF-8 检验 + `REQUIRE_UTF8`/`ALLOW_RAW` 显式分层策略可在零 `setlocale()` 下实现 **0 `SIGSEGV`**（绝不拿 `BINARY` 掩盖编码问题）；`TASK-03` 确认插桩 TSan 下 `tar`/`pax` 0 竞态，而 ZIP `mktime`/`localtime_r`（`archive_time.c:80,102`）会在 `libc` 时区缓存上触发 3 次 TSan 告警（约束运行期必须保持 `LC_CTYPE` 与 `TZ` 不可变；未来须评估脱离全局 `TZ` 的 ZIP DOS 时间转换）。
   - **POSIX 安全写盘（`P0-08`）：** 验证全 `dirfd` 相对系统调用（`openat`/`mkdirat`/`fstatat`/`renameat2(RENAME_NOREPLACE)`/`unlinkat`/`O_NOFOLLOW`/`O_DIRECTORY`/`O_EXCL`/`O_CLOEXEC`）+ 非递归堆栈深度 traversal + Mode A/B 提交回滚，10 类解压攻击及 3 类压缩竞态检测 100% 拦截通过。
5. **第三批与 Windows 实机原型结论（`P0-09`、`P0-11` `PASS`；`P0-10`、`P0-12` `PARTIAL`）：**
   - `P0-09` 在真实 Windows 11 NTFS（`clang 23.1.4` + 原生 MSVC `cl 19.52.37029`）完成 UTF-16、`\\?\` 357 字符长路径、保留名/尾点空格、无特权 NTFS Junction 防护与文件锁语义验证；
   - `P0-10` 选定 `utf8proc`（MIT，`358 KB`）计算跨平台内存碰撞键，并已补齐 Windows NTFS 真卷验证（大小写碰撞 `win_err=80`、NFC vs NFD 共存 `win_err=0`），尚待 macOS APFS 真卷复测；
   - `P0-11` 完成 Linux ELF `.so` 与 Windows `arcx_proto.dll`/`arcx_proto_cpp.dll`（`COFF-x86-64` 严格 9 符号导出）双端 C11/C++17 ABI 导出原型验证（仍不冻结正式公共 API）；
   - `P0-12` 建立 Linux GCC/Clang/ASan+UBSan/TSan/`clang-tidy` 流水线（TSan 如实保留 `P0-07` `libc mktime` 告警）及 Windows 独立脚本 `run_windows_checks.ps1`。
