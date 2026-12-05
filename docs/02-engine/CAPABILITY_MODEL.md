# 后端能力模型与探测机制（v1.0.1）

本文档回应审查报告中“仅凭 `libarchive` 版本号和宏无法完整代表真实可用能力”的问题，重新定义可追踪可信度的四层能力探测体系。

## 1. 为什么版本号不等于能力（`DECIDED`）

在经核查本地 `libarchive 3.8.11` 头文件（`/usr/include/archive.h`）后确认：
- `archive_read_format_capabilities()` **仅**返回加密检测相关位掩码（`ENCRYPT_DATA` / `ENCRYPT_METADATA`）；
- `archive_version_details()` 与 `archive_*_version()` 仅报告编译时链接的库名称和版本字符串；
- `libarchive` **不提供**通用的运行时接口来直接回答“ZIP 写入是否支持 Zstandard 压缩方法”、“7z 是否允许加密头”、“Zstd 多线程选项是否生效”或“当前构建是否支持流式写 ZIP64”。

因此，**严禁仅凭 `archive_version_number() >= X` 就推断某格式的所有操作均可用。**

## 2. 能力维度定义（`DECIDED`）

每个后端按 **`(format_id, filter_id, operation)`** 三元组报告能力：
- **操作（`operation`）：** `read`、`write`、`list`、`test`、`stream_read`、`stream_write`。
- **特性标志（`features`）：** `compression_level`、`multithread`、`encryption_read`、`encryption_write`、`encryption_metadata`、`solid_archive`、`unicode_names`、`large_file`、`sparse_files`、`symlink_metadata`、`hardlink_metadata`、`seek_required`、`random_access`。

### 2.1 能力状态（`state`）
- `SUPPORTED`：经验证确认可用。
- `LIMITED`：可用但存在明确限制（必须附带 `reason`，例如“不支持流式写入”、“仅支持读取，不支持创建”）。
- `UNSUPPORTED`：后端设计或算法本质不支持（例如 `rar` 写入）。
- `DISABLED`：被 ARCX 安全策略或构建配置主动禁用（例如冷门高危格式嗅探、外部命令回退、ZipCrypto 写入）。
- `UNAVAILABLE`：运行时缺失底层库支持或环境变量/环境条件不满足。
- `UNKNOWN`：未探测或无法可靠验证。**引擎严格禁止将 `UNKNOWN` 当成 `SUPPORTED` 参与自动策略候选！**

---

## 3. 四层探测来源与可信度模型（`DECIDED` / `TO_VALIDATE`）

每条能力记录必须附带 **`evidence_source`（探测来源）** 与 **`confidence`（可信度等级）**：

| 层级 | 探测方式 | 可信度 | 适用范围与局限 |
|---|---|---|---|
| **L1：编译期特征检测** | 构建系统（CMake `check_symbol_exists` / 头文件版本宏） | `LOW`–`MEDIUM` | 仅反映编译期头文件，**当使用系统动态链接库（`ADR-0003` 系统模式）时，运行期实际加载的 `.so`/`.dll` 可能与编译期不同！** |
| **L2：运行时库/版本/符号探测** | 调用 `archive_version_number()`、`archive_*_version()`、`archive_version_details()`，检查非空库指针 | `MEDIUM` | 能确认运行期实际链接了 `zlib`/`libzstd`/`liblzma`/加密库，避免把外部程序回退误算成原生支持。 |
| **L3：版本与构建特征映射** | 结合运行期版本与后端已知特性规则表（如特定版本引入/移除了某编码器） | `MEDIUM` | 只能作为辅助约束与限制标注依据，**不能独立背书未测试选项（如多线程/加密写入）**。 |
| **L4：受控微型操作探针（Micro-Probes）** | 在内存缓冲区（如 `archive_write_open_memory` / `archive_read_open_memory`）上实例化最小对象，验证 `set_format` + `add_filter` + `set_options` + 写入/读取 1 字节样本并检查是否返回 `ARCHIVE_OK`（无 `ARCHIVE_WARN` 外部回退） | **`HIGH`（最高可信度）** | **唯一能证明组合能力（如 `tar + zstd + threads=2` 或 `zip + aes256`）在当前运行库上真实可用的证据。** 必须在进程内纯内存或独立受控临时对象中运行，零磁盘副作用。 |

### 可信度降级原则（`DECIDED`）
- 仅在 `L4` 微型探针通过（且核心契约测试在 CI 中已覆盖）时，能力才标记为 `SUPPORTED` + `HIGH` 置信度；
- 若仅依赖 L2/L3 推理而未做组合探针，最多标记为 `LIMITED` 或 `UNKNOWN`（不允许 `Policy Engine` 将其作为高确定性自动首选）；
- 运行 `arcx doctor` 时，输出各层探测结果与缓存/实时探针结论（`P0-02`、`P0-03`、`P0-05` 验证内存探针开销应控制在毫秒级，`TO_VALIDATE`）。

---

## 4. Phase 0 实测与源码审计基线补充（`libarchive 3.8.11-2` @ Arch Linux x86_64，GCC & Clang 验证）

以下为 `P0-01`–`P0-08` 已取得源码、Sanitizer 及双编译器实测验证的能力结论（其余环境仍需按四层探测动态判定）：
- **容器与流式：**
  - `pax_restricted` / `pax` / `tar_gnutar`：`read`/`write`/`stream_read`/`stream_write` = **`SUPPORTED`**（实测支持 271B 长路径与空文件）。**编码限制（`P0-07`）：** 若宿主进程处于 `"C"`/`"POSIX"` locale（`LC_CTYPE=ANSI_X3.4-1968`），调用 `archive_entry_update_pathname_utf8()` 写入非 ASCII 路径会在 `libarchive 3.8.11` PAX 写入器触发 `SIGSEGV`（`archive_write_set_format_pax.c:338,1172`），须改用 `hdrcharset=BINARY` 或由运行环境保证 UTF-8 locale；启用 UTF-8 转换时 `libarchive` 会将 NFD 自动规范化为 NFC。
  - `tar_ustar`：`write`/`stream_write` = **`LIMITED`**（超过传统路径长度限制即返回 `ARCHIVE_FAILED`，不可作默认写入容器）。
  - `zip` (`deflate`/`store`)：`read`/`write`/`stream_write` = **`SUPPORTED`**；`stream_read` (`zip_streamable`) = **`LIMITED`**（`libarchive` 写出 ZIP 使用 Data Descriptor，`stream_read` 时局部头 `archive_entry_size_is_set()==0`，且不支持需 seek 的 SFX/原地修改 ZIP）。另不支持 `hdrcharset=BINARY`（`opt=-30`）。
  - `zip_zstd`：`read`/`write`/`stream_write` = `SUPPORTED`（`stream_read` = `LIMITED`），但被传统 Info-ZIP `unzip 6.00` 拒绝（`PK compat v6.3`）且 L4 探针耗时 ~31 ms；**禁用作 `portable` 方案**，L4 探针须支持进程内缓存或惰性探测。
  - `zip` 加密（`P0-05`）：在 `OpenSSL 4.1.0` 链接下，`libarchive 3.8.11` 对 `store`/`deflate`/`zstd`/`lzma`/`xz` × `aes128`/`aes256`/`zipcrypt` 的读写均返回 `ARCHIVE_OK` 并可通过 `7z 26.06` 交叉校验（`unzip 6.00` 不支持 AES 及 zstd/lzma/xz）。按 ARCX 安全策略，`ZipCrypto` 写入永久 `DISABLED`，且 `0.x` 首版加密写入默认维持保守禁用/按策略显式开启前 `DISABLED` 状态。
  - `7zip`：seekable `read`/`write` = **`SUPPORTED`**；`stream_read` = **`UNSUPPORTED`**（`Seek error`）。
- **过滤器、多线程与内存限制：**
  - `zstd` 写入：`threads` = **`SUPPORTED`**（`1`/`2`/`4` 线程加速约 `2.41x`，输出一致）；解压窗口默认受 `libzstd` `128 MiB`（`ZSTD_WINDOWLOG_LIMIT_DEFAULT=27`）制约但**不可通过 `libarchive` 向下收紧**。
  - `xz` 写入：`threads` = **`SUPPORTED`**（`threads!=1` 切换为 `lzma_stream_encoder_mt()` 分块编码，产出字节与单线程不同且 `-T4` RSS 达 `191 MiB`，需受总内存乘数预算制约）。
  - `gzip` / `bzip2` / `lz4` 写入：`threads` = **`UNSUPPORTED`**（`Undefined option`）。另 **`TASK-01` 源码审计与实测证实**：`libarchive 3.8.11` `archive_read_support_filter_gzip.c:365,426` 使用原始 DEFLATE `-15` 且留有 `/* XXX TODO: Verify the length and CRC. */`，导致 `.tar.gz` 外层 gzip CRC32/ISIZE 损坏即使启用 `read_concatenated_archives=1` 仍返回 `ARCHIVE_EOF` (`errno=0`)；`test`/`verify` 及严格模式必须挂载 ARCX 单遍 `zlib(15+16)` 旁路校验并在逻辑 EOF 后排空至物理 EOF。
  - **解压算法内存限制（`codec_memory_limit`）：** 源码证实 `archive_read_set_filter_option()` 为空桩（`archive_read_set_options.c:110`），`XZ`/`LZMA` 硬编码 `LZMA_MEMLIMIT = UINT64_MAX`，`ZIPX-XZ` 亦为 `UINT64_MAX`，`7z` `lzma_raw_decoder` 无内存校验。因此经 `libarchive` 执行解压时：`xz`/`lzma`/`lzip`/`7z`/`zipx` 内部解码内存限制为 **`UNSUPPORTED`**，`zstd` 为 **`LIMITED`（固定 128 MiB）**，`gzip`/`bzip2`/`lz4` 为 **`SUPPORTED`（协议天然有界 ≤ 8 MiB）**。
- **外部程序阻断（双锁守卫）：**
  - 源码确认所有外部命令均经 `__archive_create_child()`，且全过滤回退均在注册时返回 `ARCHIVE_WARN`（注意：`ARCHIVE_WARN` 发生时外部 bidder 已被挂载到句柄！）；`archive_read_support_filter_all()` 会清除警告并返回 `ARCHIVE_OK`。
  - 必须执行双锁：1) `archive_*_version() != NULL` 预筛（永久屏蔽 `lrzip`/`grzip` 及未链接原生库的 `lzop` 等）；2) 严格要求注册返回值 `== ARCHIVE_OK`（遇 `ARCHIVE_WARN` 立即 `archive_*_free()` 销毁句柄），禁用 `*_program` 与 `filter_all`/`by_name`/`by_ext`。GCC & Clang 24 项守卫测试全部 0 `execve`/0 `fork`/0 `SIGPIPE`。
- **取消、超时与并发（`P0-06`, `P0-07`）：**
  - 高压缩比炸弹必须在每轮 `archive_read_data_block()` 外层循环与 I/O 回调双点检查取消/超时令牌，且优先依据上下文原子状态判定取消/超时（不得直接依赖常被覆写为 `errno=-1`/`134` 的 `archive_errno()`）。
  - `tar`/`pax`/`gzip`/`zstd` 独立句柄并发在 TSan 下为 0 竞态；`zip` 读写时间戳调用 `mktime()`/`localtime_r()`（依赖全局 `TZ`）。

## 5. 结构化能力报告示例（`PLANNED`）

```json
{
  "schema_version": 1,
  "backend_id": "libarchive",
  "backend_version": "3.8.11",
  "format_id": "tar+zstd",
  "capabilities": {
    "read":         {"state": "SUPPORTED", "confidence": "HIGH",   "source": "runtime_probe"},
    "write":        {"state": "SUPPORTED", "confidence": "HIGH",   "source": "runtime_probe"},
    "stream_read":  {"state": "SUPPORTED", "confidence": "HIGH",   "source": "runtime_probe"},
    "stream_write": {"state": "SUPPORTED", "confidence": "HIGH",   "source": "runtime_probe"},
    "multithread":  {"state": "TO_VALIDATE", "confidence": "LOW",  "source": "version_map", "reason": "需 P0-03 验证 threads 选项是否实际透传生效"}
  }
}
```
*(注：上例用于展示数据模型与可信度字段表达，具体运行结果以 Phase 0 与运行时真实探针为准。)*
