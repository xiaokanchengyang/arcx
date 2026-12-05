# ARCX Phase 0 第一批收口任务（P0-01～P0-04）工作与验证汇总

> **[v1.0.4 历史快照说明]** 本文件保留为第一批收口完成时的历史记录快照（后续已完成第二批、第三批、Windows 实机及 v1.0.4 全量收口）；当前全量 `P0-01`～`P0-12` 唯一权威状态请见 [`docs/05-quality/PHASE0_RESULTS.md`](docs/05-quality/PHASE0_RESULTS.md) 与 [`PHASE0_CLOSURE_V1_0_4.md`](PHASE0_CLOSURE_V1_0_4.md)。

> **用途：** 汇总本轮针对 Phase 0 第一批收口（`TASK-01`～`TASK-04`）所做的全部工作、命令、源码定位、实测结果、文档同步及待确认架构决策，供人工及外部模型（GPT）独立校验。

---

## 1. 本轮执行范围与约束遵守

- **基线目录：** `/home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack`
- **严格边界：** 仅执行 `P0-01`～`P0-04` 的收口验证与架构同步；**未**启动 `P0-05`～`P0-08`，**未**开始 `0.1 Core Skeleton` 业务开发，**未**冻结公共 C API。
- **工程合规：** 全原型保持 ISO C11（`-std=c11`, `CMAKE_C_EXTENSIONS OFF`）、`CMake 4.5.1 + Ninja 1.13.2`、`-Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror` 零警告；禁止使用 `system()`、`popen()`、`archive_write_disk`、`archive_read_support_format_all()`。

---

## 2. 本轮新增与修改的文件清单

### 2.1 新增/更新的测试代码与脚本（`tests/phase0/`）
- **支持双编译器参数化运行：**
  - 更新 `tests/phase0/p0_02_format_matrix/run.sh`（支持 `gcc` / `clang` 参数并分别归档产物与日志）
  - 更新 `tests/phase0/p0_03_filter_matrix/run.sh`（支持 `gcc` / `clang` 参数）
- **重做 `P0-04` 独立子进程 Canary 测试：**
  - 重写 `tests/phase0/p0_04_external_fallback/src/main.c`（拆分为 16 个独立单用例入口，不全局屏蔽 `SIGPIPE` 以真实暴露无守卫崩溃风险，实现“前置版本探针 + 严禁 `ARCHIVE_WARN` 立即释放”双锁验证）
  - 重写 `tests/phase0/p0_04_external_fallback/run.sh`（每项测试独立子进程跑在 `strace -f -e trace=execve,clone,clone3,vfork,fork -e signal=SIGPIPE` 下，自动统计退出码、终止信号、`SIGPIPE`、`fork/clone`、`execve` 与 Canary 命中，禁止异常退出误判 `PASS`）
  - 更新 `tests/phase0/p0_04_external_fallback/README.md`

### 2.2 新增专项日志与 4 份核心交付报告（`tests/phase0/reports/`）
- **新增 Clang 原始运行日志：**
  - `tests/phase0/reports/p0_02_format_matrix_clang.log`
  - `tests/phase0/reports/p0_03_filter_matrix_clang.log`
  - `tests/phase0/reports/p0_04_external_fallback_clang.log`（及对应 `p0_04_external_fallback.log` 与 `case_logs/{gcc,clang}/*.strace`）
- **新增 4 份正式报告：**
  1. `tests/phase0/reports/p0_clang_validation.md`（`TASK-01`：GCC 16.2.1 vs Clang 23.1.5 完整对比）
  2. `tests/phase0/reports/p0_codec_memory_analysis.md`（`TASK-02`：`max_codec_memory_bytes` 源码核查与 A/B/C 方案分析）
  3. `tests/phase0/reports/p0_external_source_audit.md`（`TASK-03`：`libarchive 3.8.11` 外部进程调用全路径源码审计与双编译器 `strace` 证据）
  4. `tests/phase0/reports/p0_first_batch_review.md`（`TASK-04` 与第一批综合复核）

### 2.3 同步更新的设计与状态文档（`docs/`）
- `docs/02-engine/CAPABILITY_MODEL.md`
- `docs/02-engine/FORMAT_SUPPORT.md`
- `docs/03-security/RESOURCE_AND_CONCURRENCY.md`（明确拆分 **Codec Memory Limit**、**Output Memory Limit**、**Total Resource Budget**，禁止混淆或静默降级）
- `docs/decisions/ADR-0006-libarchive-boundary.md`
- `docs/05-quality/PHASE0_RESULTS.md`（`P0-01`–`P0-04` 全部更新为 `PASS`）
- `docs/PROJECT_STATUS.md`
- `docs/ROADMAP.md`

### 2.4 获取的匹配外部源码与打包脚本（`/tmp/` 只读审计基准，未修改仓库构建）
- `/tmp/libarchive-3.8.11.tar.xz`（SHA256: `a3dc0872b1b39da34dc18ef1b944f0f11ffd37425d70ae04be679279f1cf43d2`），解压至 `/tmp/libarchive-3.8.11/`
- `/tmp/libarchive_arch_PKGBUILD`（Arch `3.8.11-2` 构建脚本，确认 `_backports=()`、`_reverts=()` 无发行版补丁，`./configure --prefix=/usr --without-nettle --disable-static`）

---

## 3. 四项收口任务核心成果摘要

### TASK-01：Clang 全量复跑与 GCC/Clang 对比
- **命令：**
  - `tests/phase0/p0_02_format_matrix/run.sh clang`
  - `tests/phase0/p0_03_filter_matrix/run.sh clang`
  - `tests/phase0/p0_04_external_fallback/run.sh gcc` 与 `run.sh clang`
- **结果：** `P0-01` 至 `P0-04` 在 `GCC 16.2.1` 与 `Clang 23.1.5` 下全部零警告编译并运行通过；全部能力判定、错误返回、产物字节数、线程缩放趋势及 `strace` 行为完全一致，无编译器差异风险。

### TASK-02：`max_codec_memory_bytes` 专项研究与架构方案
- **源码实证：**
  - `archive_read_set_options.c:110-123`：`archive_set_filter_option()` 为空桩，全部参数 `(void)` 忽略，`m != NULL` 直接返回 `ARCHIVE_WARN - 1`（转为 `ARCHIVE_FAILED: Unknown module name`）。
  - `archive_read_support_filter_xz.c:67-73, 508-513`：`LZMA_MEMLIMIT` 在 `liblzma >= 5` 下宏定义为 `UINT64_MAX`（关闭限制）；`lzip` 硬上限 `512 MiB`。
  - `archive_read_support_format_zip.c:2086, 2138`：`ZIPX-XZ` 传 `UINT64_MAX`；`ZIPX-LZMA` 硬编码 `576 MiB`。
  - `archive_read_support_format_7zip.c:1558`：`lzma_raw_decoder` 前未检查 `lzma_raw_decoder_memusage`。
  - `archive_read_support_format_xar.c:1560-1565`：使用 `LZMA_MEMLIMIT`（`UINT64_MAX`）。
  - `archive_read_support_filter_zstd.c:242` / `zip.c:2894` / `7zip.c:1622`：未调用 `ZSTD_DCtx_setParameter(..., ZSTD_d_windowLogMax, ...)`，仅受 `libzstd` 默认 `128 MiB`（`ZSTD_WINDOWLOG_LIMIT_DEFAULT=27`）约束且不可向下收紧。
  - `gzip`（~32 KiB 窗口）、`bzip2`（~3.7 MiB）、`lz4`（≤8 MiB 块）天然有界。
- **架构结论（已写入 `RESOURCE_AND_CONCURRENCY.md` 与 `ADR-0006`）：**
  1. 严格区分 **Codec Memory Limit**、**Output Memory Limit**、**Total Resource Budget**；
  2. 立即实施 **方案 A + C**：诚实将 `libarchive` 对 XZ/LZMA/Lzip/7z/ZIPX 解压内存限额标为 `UNSUPPORTED`（Zstd 为 `LIMITED: 128 MiB`），当调用方要求硬性 `max_codec_memory_bytes` 时**直接拒绝执行，绝不静默降级**；
  3. 后续建议采纳 **方案 B（待拍板新 ADR-0011）**：仅针对裸流（`--stream`）及 TAR 外层过滤器（`tar+xz`/`tar+zstd`）引入直连 `liblzma`/`libzstd` 的轻量原生流解码适配器，容器内部（7z/ZIPX）保持 `UNSUPPORTED` + 严格模式拒绝。

### TASK-03：`P0-04` 外部程序回退源码审计与独立子进程实测
- **源码全路径：** 全库外部进程唯一入口为 `__archive_create_child()`（`filter_fork_posix.c:83` / `filter_fork_windows.c:98`），全库零 `system()` / `popen()`。
- **关键风险：** 所有外部回退过滤器在返回 `ARCHIVE_WARN` 前已完成注册挂载；`archive_read_support_filter_all()` 会清除警告并返回 `ARCHIVE_OK`。
- **双锁守卫验证（GCC & Clang 各自独立子进程）：**
  - **Suite 1（21 进程：`native_{gzip,zstd,xz,bzip2,lz4}` + `builtin_{compress,b64}` × normal/empty/canary `PATH`）：** 21/21 `rc=0`, `sigpipe=0`, `fork/clone=0`, `ext_exec=0`, `canary=0` -> **`PASS`**。
  - **Suite 2（3 进程：`double_lock_{lzop,lrzip,grzip}` 遇到非 `ARCHIVE_OK` 立即 `free`）：** 3/3 `rc=0`, `sigpipe=0`, `fork/clone=0`, `ext_exec=0`, `canary=0` -> **`PASS`**。
  - **Suite 3（12 进程无守卫对照）：** `empty PATH` 下 `lzop`/`lrzip`/`grzip` 写入全部以 `rc=141`（`SIGPIPE`）崩溃；`canary PATH` 读写全部命中 Canary 并触发 `vfork`+`execve`。
- **结果：** `P0-04` 正式升级为 **`PASS`**。

### TASK-04：`P0-02`、`P0-03` 8 项细化复核
- 确认 `tar_ustar` 写能力 `LIMITED`（271B 长路径失败）；`tar_gnutar`/`pax_restricted`/`pax` 全 `SUPPORTED`；
- 确认 ZIP 写使用 Data Descriptor，`zip_streamable` `stream_read` 时头部 `archive_entry_size_is_set()==0`（`LIMITED`）；`zip_zstd` 被 `unzip 6.00` 拒绝且 L4 耗时 ~31 ms；
- 确认 `7zip` `stream_read` 为 `UNSUPPORTED`（`Seek error`）；
- 源码定位 `xz` 多线程输出字节差异（`archive_write_add_filter_xz.c:224-235`：`threads != 1` 走 `lzma_stream_encoder_mt()` 分块编码，32 MiB 样本 `-T1` `11,976,064B` vs `-T2/-T4` `11,954,480B`，且 `-T4` RSS 升至 ~191 MiB）。

---

## 4. 当前状态与下一步

- **第一批技术验证：** `P0-01`–`P0-04` 全部 **`PASS`**。
- **待人工/架构最终确认：** 是否批准在后续阶段通过新 ADR（`ADR-0011`）引入面向裸流及 TAR 外层过滤的原生 `liblzma`/`libzstd` 流解码适配器（配合当前方案 A+C 拒绝规则），并批准启动 **`P0-05`～`P0-08`**。
