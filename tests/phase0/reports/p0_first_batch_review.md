# ARCX Phase 0 第一批（P0-01～P0-04）收口综合复核报告

**任务编号：** TASK-04 & 综合收口  
**复核日期：** 2026-12-04  
**基线版本：** ARCX Design Pack v1.0.1 + `libarchive 3.8.11-2`

---

## 1. 第一批 4 项任务最终状态总览

| 编号 | 验证项目 | GCC 状态 | Clang 状态 | 源码审计 | 综合判定 |
|---|---|---|---|---|---|
| `P0-01` | 构建环境与最小 CMake C11 工程 | `PASS` | `PASS` | N/A | **`PASS`** |
| `P0-02` | 核心格式能力矩阵（TAR/PAX/ZIP/7Z） | `PASS` | `PASS` | 已交叉核对 | **`PASS`** |
| `P0-03` | 过滤器、多线程与内存限制验证 | `PASS` | `PASS` | 已核对（暴露缺口） | **`PASS`** *(含架构限制结论)* |
| `P0-04` | 外部程序回退验证（双编译器独立子进程 + 源码） | `PASS` | `PASS` | 已全量审计 `3.8.11` | **`PASS`** |

---

## 2. TASK-04 八大重点项复核结论（按能力模型口径拆分）

1. **USTAR 长路径限制（已复核）：**
   - 实测 `tar_ustar` 在 271 字节嵌套路径下 `write_header` 失败（`ARCHIVE_FAILED`），而 `L4_PROBE`（9 字节短路径）成功。
   - **能力状态：** `write` / `stream_write` = **`LIMITED`**（仅支持传统 USTAR 路径长度限制，不得作为默认写入容器）。
2. **GNU TAR / PAX 长路径兼容（已复核）：**
   - `tar_gnutar`、`pax_restricted`、`pax` 在可寻址与非寻址流写入/读回下均完整支持 271 字节长路径、空文件及多文件，且外部 `tar 1.35` 双向验证通过。
   - **能力状态：** `read` / `write` / `stream_read` / `stream_write` = **`SUPPORTED`**（推荐默认目录容器为 `pax_restricted`）。
3. **ZIP Data Descriptor（已复核）：**
   - `libarchive` 写入 ZIP（无论 `open_memory` 还是 stream callback）在局部文件头中置位 Data Descriptor 标志（bit 3），局部头未提前写入精确文件长度，实际尺寸位于数据后的 Data Descriptor 与末尾中央目录中。
4. **ZIP Stream Read 的真实大小语义（已复核）：**
   - `archive_read_support_format_zip_streamable()` 读取上述流式 ZIP 时，在 `archive_read_next_header()` 阶段 **`archive_entry_size_is_set(entry) == 0`**（返回大小为 `0` 直到读完实体数据块）。但 `archive_read_data_block()` 仍能正确返回全部完整字节。
   - **能力状态：** ZIP `stream_read` = **`LIMITED`**（必须按实际解码字节实时执行资源配额，不得信任头声明 `size`；且无法在流式模式下处理需要 seek 的 SFX 或修改过中央目录的 ZIP）。
   - **额外生态兼容性：** `zip_zstd` 可被 `libarchive` 自读写和 `7z 26.06` 校验，但被 `Info-ZIP unzip 6.00` 拒绝（`PK compat v6.3`），且 L4 探针耗时高达 `~31 ms`。`zip_zstd` **严禁**纳入 `portable` 默认方案。
5. **7z Seek 依赖（已复核）：**
   - `7zip` 在非 seek 读回调下 `archive_read_next_header()` 立即失败：`ARCHIVE_FATAL (errno=-1, msg="Seek error")`。
   - **能力状态：** 7z `stream_read` = **`UNSUPPORTED`**（`seek_required = true`）；seekable `read` / `write` = **`SUPPORTED`**。
6. **XZ 不同线程数的输出差异（源码 + 实测已复核）：**
   - 实测 32 MiB 样本（level=3）：`threads=1` 输出 `11,976,064` 字节，`threads=2` 与 `threads=4` 均输出 `11,954,480` 字节。
   - **源码原因（`archive_write_add_filter_xz.c:224-235`）：** `threads == 1` 调用单流 `lzma_stream_encoder()`，而 `threads != 1`（包含 `0` 自动线程与 `>= 2`）调用分块多线程 `lzma_stream_encoder_mt()`，两者流块结构与字典重置边界不同，因此压缩结果字节流天然不同（均为合法 `.xz`）。此外 `xz -T4` 峰值 RSS 达 `190.9 MiB`（vs `-T1` `83.2 MiB`，增长超 `2.29x`）。
7. **Zstd / XZ 多线程选项实际生效情况（已复核）：**
   - `zstd`：`threads=1/2/4` 墙钟耗时从 `403.8 ms` 降至 `220.3 ms` 再降至 `167.6 ms`（`2.41x` 加速），RSS 从 `92.8 MiB` 微增至 `106.3 MiB`，输出尺寸完全一致（`11,370,625 B`）-> `multithread_write = SUPPORTED`。
   - `xz`：`threads=1/2/4` 墙钟耗时从 `6804.2 ms` 降至 `1810.8 ms`（`3.76x` 加速），但内存膨胀剧烈 -> `multithread_write = SUPPORTED (HIGH_MEMORY_MULTIPLIER)`。
   - `gzip` / `bzip2` / `lz4`：`threads` 选项报 `Undefined option` -> `multithread_write = UNSUPPORTED`。
8. **各过滤器内存限制的真实能力（源码 + 实测已复核）：**
   - `archive_read_set_filter_option()` 在 `libarchive 3.8.11` 中为纯空桩函数（`archive_read_set_options.c:110-123`）。
   - XZ/LZMA 在 `libarchive` 内部硬编码 `LZMA_MEMLIMIT = UINT64_MAX`（不限内存）；ZIPX-XZ 同样为 `UINT64_MAX`；7z `lzma_raw_decoder` 无内存校验；Zstd 受限于库默认 `128 MiB` 且不可下调；只有 `gzip`（~32 KiB 窗口）、`bzip2`（~3.7 MiB）、`lz4`（≤8 MiB 块）天然有界。
   - **结论：** 若通过 `libarchive` 执行解压，XZ/LZMA/Lzip/Zstd 的自定义 `max_codec_memory_bytes` 当前均为 **`UNSUPPORTED`**（或 `LIMITED` 不可下调）。

---

## 3. 遗留风险与架构修改建议摘要

1. **必须由架构确认的关键抉择（见 `p0_codec_memory_analysis.md`）：**  
   针对 `max_codec_memory_bytes` 缺口，建议：
   - 立即将 `libarchive` 路径的 `codec_memory_limit` 诚实标为 `UNSUPPORTED`，且在调用方要求硬保证时**拒绝执行**（不静默降级）；
   - 同时规划在后续阶段为裸流（`--stream`）及 TAR 外层流（`tar+xz`/`tar+zstd`）引入直连 `liblzma` / `libzstd` 的原生流解码适配器以提供真正可执行的内存限制。
2. **建议同步修订 ADR：**
   - 更新 [`ADR-0006`](../../docs/decisions/ADR-0006-libarchive-boundary.md)（已补充实测结果与双锁守卫细节）；
   - 后续按人工确认新增或修订关于原生 Codec Stream Adapter（`xz`/`zstd` 内存限制补齐）的 ADR。
3. **跨平台待验证提示：** 本轮结论均基于 Arch Linux x86_64；Windows（MSVC + `CreateProcessA` + Win32 文件/长路径）与 macOS（APFS + `posix_spawnp`）仍需在 `P0-09`–`P0-11` 与 CI 上单独实测验证，不得直接外推为全平台通过。

---

## 4. 第一批正式关闭评估

- **技术验证层面：** `P0-01`、`P0-02`、`P0-03`、`P0-04` 全部拥有双编译器构建日志、交叉验证输出、`strace` 证据及匹配版本 `libarchive 3.8.11` 源码级审计支撑，均已达到 **`PASS`** 标准。
- **准入下一批前提：** 一旦架构确认 `max_codec_memory_bytes` 的处理策略（方案 A+C 拒绝策略 vs 后续补充方案 B 原生流解码器），第一批（`P0-01`–`P0-04`）即可正式关闭，并启动 **`P0-05` 至 `P0-08`**。
