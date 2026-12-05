# ARCX Phase 0 第三批任务及第二批风险收口工作与验证汇总

> **[v1.0.4 历史快照说明]** 本文件保留为第三批（v1.0.2）执行时的历史记录快照（后续已在 v1.0.3 完成 Windows `P0-09`/`P0-11` 实机验证，并在 v1.0.4 完成 `P0-07`/`P0-10`/`P0-12` 收口与 `0.1` 骨架预设计）；当前全量 `P0-01`～`P0-12` 唯一权威状态请见 [`docs/05-quality/PHASE0_RESULTS.md`](docs/05-quality/PHASE0_RESULTS.md) 与 [`PHASE0_CLOSURE_V1_0_4.md`](PHASE0_CLOSURE_V1_0_4.md)。

> **用途：** 汇总本轮针对 Phase 0 第二批风险收口（`TASK-01`～`TASK-03`）及第三批（`P0-10`、`P0-11`、`P0-12`）的全部源码、构建与测试脚本、GCC / Clang / ASan+UBSan / TSan / `clang-tidy` / CTest 实测日志、技术报告与设计同步文档，供外部审查者独立检验。

---

## 1. 本轮范围与严格禁用红线遵守情况

- **仅处于 Phase 0 技术验证阶段：** 未进入 `0.1 Core Skeleton`、未开发正式产品压缩/解压功能、未冻结正式公共 C API、未实施 `ADR-0011` 原生 Codec Backend（继续执行已批准的 `max_codec_memory_bytes` 方案 A + C）。
- **`P0-09`（Windows）严格保持 `NOT_TESTED`：** 未编写或运行任何 Linux 伪造替代测试。
- **零禁令违规：** 全原型的标准库约束为 ISO C11（`CMAKE_C_EXTENSIONS OFF`，`-Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror`）与 C++17 ABI Consumer 测试；未使用 `system()`、`popen()`、`archive_write_disk()`、`archive_read_support_format_all()`，未修改系统 `/etc/locale.gen`，未在库代码中调用 `setlocale()`，未屏蔽第三方 `libarchive`/`libc` TSan 告警。

---

## 2. 实测环境与工具链版本（Arch Linux x86_64）

| 组件 | 实测版本 / 来源 |
|---|---|
| `gcc` / `g++` | `16.2.1 20260810` |
| `clang` / `clang++` / `clang-tidy` | `23.1.5` |
| `cmake` / `ctest` / `ninja` | `4.5.1` / `4.5.1` / `1.13.2` |
| `libarchive` | `3.8.11`（运行时详情：`zlib/1.4 liblzma/5.8.4 bz2lib/1.0.8 liblz4/1.11.1 libzstd/1.6.0 libxml2/2.15.4 openssl/4.1.0 libb2/bundled libacl/2.4.0`） |
| 系统 pkg-config 依赖 | `zlib 1.4`, `libzstd 1.6.0`, `liblzma 5.8.4`, `libutf8proc 2.12.0` (`358 KB`), `openssl 4.1.1`, `icu-uc 78.3` |
| 外部交叉工具 & 调试 | `strace 7.3`, `7-Zip 26.06`, `Zip 3.0`, `UnZip 6.00`, 宿主机 `locale -a`: `C`, `C.utf8`, `POSIX`（缺 `en_US.UTF-8`） |

---

## 3. 第二批（`P0-05`～`P0-08`）风险收口情况

### 3.1 `TASK-01`：`.tar.gz` 完整性验证（[CANCELLATION_AND_ERROR_VALIDATION.md](tests/phase0/reports/CANCELLATION_AND_ERROR_VALIDATION.md)）
- **源码双重缺口实证：**
  1. [archive_read_support_format_tar.c:777,805](file:///tmp/libarchive-3.8.11/libarchive/archive_read_support_format_tar.c#L777-L805)：TAR 读取器遇到 512B 全零结束块即返回 `ARCHIVE_EOF`，除非开启 `read_concatenated_archives=1` 否则不继续耗尽底层流。
  2. [archive_read_support_filter_gzip.c:365-366,426](file:///tmp/libarchive-3.8.11/libarchive/archive_read_support_filter_gzip.c#L426)：`libarchive 3.8.11` 使用 `inflateInit2(..., -15)`（原始 DEFLATE）且在 `consume_trailer()` 行 426 遗留 **`/* XXX TODO: Verify the length and CRC. */`**，即使启用 `read_concatenated_archives=1` 仍**完全跳过 CRC32 与 ISIZE 校验**。
- **收口实现与双编译器矩阵（7 项用例全部符合预期）：** 在 `p0_06_cancellation/src/main.c` 中原型实现单遍 `read_callback` 旁路 `zlib 1.4` `inflateInit2(..., 15 + 16)` + 逻辑 EOF 后物理排空（支持 `inflateReset` 多段串联 gzip）：
  - `libarchive` 默认 & `concat=1` 均将 `targz_corrupt_crc32`、`targz_corrupt_isize`、`targz_trailing_garbage` 误判为 `ARCHIVE_EOF` (`errno=0`)；
  - ARCX `zlib(15+16)` 旁路校验精确拒绝全部 5 类损坏/截断/尾垃圾样本（`incorrect data check` / `incorrect length check` / `incorrect header check` / `REJECT_TAR`）并放行单段与双段合法 `.tar.gz`。

### 3.2 `TASK-02`：PAX `"C"` Locale `SIGSEGV` 防护（[LOCALE_AND_PATH_ENCODING.md](tests/phase0/reports/LOCALE_AND_PATH_ENCODING.md)）
- **崩溃根因：** `archive_write_set_format_pax.c:338,1172` 未检查 `archive_entry_pathname()` 返回 `NULL` 直接 `strlen()`，导致非 UTF-8 locale 下调用 `archive_entry_update_pathname_utf8()` 写入非 ASCII PAX 路径（以及 `C.utf8` + `BINARY` 下对非法 UTF-8 字节调用 `update_pathname_utf8()`）引发 `SIGSEGV`。
- **收口实现（0 `setlocale()`，0 `SIGSEGV`）：** 新增只读 `nl_langinfo(CODESET)` + 严格 RFC-3629 UTF-8 检查 + 显式策略区分（`REQUIRE_UTF8` vs `ALLOW_RAW_FALLBACK`），绝不拿 `BINARY` 模式掩盖编码缺失；在 `C`、`POSIX`、`C.utf8` 下覆盖 ASCII、中文、Emoji、NFC、NFD、`\xFF\xFE` 原始字节 36 项组合回归零崩溃通过。

### 3.3 `TASK-03`：`TZ` 与线程安全约束（[LOCALE_AND_PATH_ENCODING.md](tests/phase0/reports/LOCALE_AND_PATH_ENCODING.md)）
- **真实调用链复核：** 插桩版 `libarchive 3.8.11` TSan 追踪到 ZIP 读写阶段通过 `archive_read_support_format_zip.c:4397,1301` 与 `archive_write_set_format_zip.c:1159` 调用 `__archive_dos_to_unix`（`archive_time.c:80` `mktime(&ts)`）和 `__archive_unix_to_dos`（`archive_time.c:102` `localtime_r()`），进入未插桩 `libc.so.6` `__tzstring` (`free`/`strdup`) 产生 3 条 TSan 数据竞争告警。
- **处理原则：** **完整保留原始 `p0_07_locale_tsan.log`（及 `P0-12` TSan exit=8）**，不屏蔽、不轻率定性为纯误报；在 `RESOURCE_AND_CONCURRENCY.md` 与 `ADR-0006` 中将 `LC_CTYPE` 与 `TZ` 进程级运行期不可变列为硬前置约束，同时标注未来需为 ZIP DOS 时间提供脱离全局 `TZ` 的转换路径；`P0-07` 如实标记为 **`PARTIAL`**。

---

## 4. 第三批（`P0-10`～`P0-12`）完成情况

- **`P0-10`（跨平台路径规范化，状态 `PARTIAL`，[PATH_NORMALIZATION_REPORT.md](tests/phase0/reports/PATH_NORMALIZATION_REPORT.md)）：**
  - 完成 `raw_bytes` / `display_utf8` / `collision_key` 三元分离原型；选型评估 **`utf8proc 2.12.0`**（MIT，动态库 `358 KB`，Unicode `18.0.0`，vs `libicuuc.so` `2.1 MB`+数据+`libstdc++`）。
  - 实测 17 组碰撞/合法性场景 × 4 种文件系统策略（`POSIX_BYTES`、`NTFS_WIN32` 1:1 大小写、`MACOS_APFS` NFD+CaseFold、`CROSS_STRICT`）在 GCC / Clang / ASan+UBSan 全通过，确认所有 Accepted 条目 `raw=INTACT`。待真实 Windows NTFS / macOS APFS 卷验证，故标 `PARTIAL`。
- **`P0-11`（C11 / C++17 ABI 原型，状态 `PARTIAL`，[ABI_PROTOTYPE_REPORT.md](tests/phase0/reports/ABI_PROTOTYPE_REPORT.md)）：**
  - 实现独立原型头文件 `arcx_proto.h` / `export.h`（明确未冻结正式 `include/arcx/`）、ELF `.map` 版本脚本、透明结构大小探测与 C++17 隐藏实现+异常防火墙；完成 C11→C（静态/动态）、C++17→C、C11→C++17（`extern "C"`）4 类 Consumer 与 `nm -D`/`readelf --dyn-syms` 审计（严格仅导出 9 个 `arcx_proto_*@@ARCX_PROTO_0.0` 符号）。待 Windows MSVC `.dll` 实编验证，故标 `PARTIAL`。
- **`P0-12`（统一质量验证流水线，状态 `PARTIAL`，[QUALITY_PIPELINE_REPORT.md](tests/phase0/reports/QUALITY_PIPELINE_REPORT.md)）：**
  - 建立 `tests/phase0/p0_12_quality_pipeline`（CMake + Ninja + CTest + GCC + Clang + ASan/UBSan + TSan + `clang-tidy` + 退出码传播），ISO C11、`CMAKE_C_EXTENSIONS OFF`、`-Werror`。
  - **实测汇总：** GCC `16/16` (`exit=0`)、Clang `16/16` (`exit=0`)、ASan+UBSan `16/16` (`exit=0`, `0` 泄漏/`0` UB，实证并妥善处理 `RLIMIT_AS` 与 ASan 影子内存冲突)、失败退出码传播（`exit=8`）、`clang-tidy` 扫描 13 份源码（150 条分类诊断无遗漏）、TSan **`15/16`（`exit=8`）** 如实保留 `P0-07` `libc` 竞态告警；`P0-09` 未纳入 Linux CTest。

---

## 5. 可独立复现命令

```bash
cd tests/phase0/p0_12_quality_pipeline
./run.sh gcc        # GCC 16.2.1 16/16 CTest
./run.sh clang      # Clang 23.1.5 16/16 CTest
./run.sh asan       # Clang ASan + UBSan 16/16 CTest
./run.sh tidy       # clang-tidy 13 files static analysis
./run.sh exitcheck  # CTest non-zero exit propagation check (rc=8)
./run.sh tsan       # Clang TSan + instrumented libarchive 3.8.11 (exits 8 on P0-07 libc mktime race)

# Standalone detailed runs:
../p0_05_encryption/run.sh gcc && ../p0_05_encryption/run.sh clang
../p0_06_cancellation/run.sh gcc && ../p0_06_cancellation/run.sh clang
../p0_07_locale/run.sh gcc && ../p0_07_locale/run.sh clang
../p0_08_posix_safety/run.sh gcc && ../p0_08_posix_safety/run.sh clang && ../p0_08_posix_safety/run.sh asan
../p0_10_path_normalization/run.sh gcc && ../p0_10_path_normalization/run.sh clang && ../p0_10_path_normalization/run.sh asan
../p0_11_abi_prototype/run.sh gcc && ../p0_11_abi_prototype/run.sh clang && ../p0_11_abi_prototype/run.sh asan
```
