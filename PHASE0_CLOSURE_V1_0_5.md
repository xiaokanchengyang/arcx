# ARCX Phase 0 外部审查修订总收口报告（v1.0.5）

- **交付版本：** `ARCX Design Pack v1.0.5`（对应归档包：`ARCX-Design-Documents-v1.0.5.zip`）
- **基线版本：** `ARCX Design Pack v1.0.4`（历史收口报告 [`PHASE0_CLOSURE_V1_0_4.md`](PHASE0_CLOSURE_V1_0_4.md) 原封保留，SHA-256 为 `d8ae2d851cea249a8dd5c4036f807c7fcbf10c164f77d53bd319c1f802a81c4c`，零改动）
- **唯一权威状态矩阵：** [`docs/05-quality/PHASE0_RESULTS.md`](docs/05-quality/PHASE0_RESULTS.md)
- **当前准入声明：** 本轮仅修订 `v1.0.4` 外部独立审查指出的问题，**未进入 `0.1` 正式业务编码、未冻结公共 C API、未实施 `ADR-0011`、未修改 `libarchive` 源码、未屏蔽 TSan 告警、macOS APFS 与 `.dylib` 实机验证继续保持 `DEFERRED`**。交付完成后即停止，等待外部独立复审批准。

---

## 1. 审查问题逐项处理表

| 任务编号 | 外部审查发现的问题 | 修订动作与验证证据 | 当前状态 |
|---|---|---|---|
| **`TASK-01`** | [`tests/phase0/p0_12_quality_pipeline/run.sh`](tests/phase0/p0_12_quality_pipeline/run.sh) 中 `run_clang_tidy()` 虽记录 `tidy_tool_err`，但最终仅依据 `actionable_warn` 判定退出码，工具执行失败可能被误放行 | 1. 拆分为独立变量 `CLANG_TIDY_TOOL_EXEC_EXIT`（二进制缺失=`127`、缺失/非法 `.clang-tidy` 配置 `--dump-config` 检查、CMake 失败或任一源文件非零退出）与诊断分类计数（`TOTAL_DIAGNOSTIC_WARNINGS` / `LINUX_GLIBC_NO_ANNEX_K_ADVISORY` / `ACTIONABLE_NON_ANNEX_K_WARNINGS`）；<br>2. 强制双门禁条件 `tidy_tool_err != 0 || actionable_warn != 0 -> exit 1`，原始输出完全保留不经过滤；<br>3. 修复管道子 shell 丢变量与函数内 `set -e` 提前终止缺陷；<br>4. 新增 `./run.sh selftest` 验证 `missing_clang_tidy_bin` (`exec=127 -> gate=1`)、`invalid_clang_tidy_config` (`exec=1 -> gate=1`)、`single_file_exec_failure` (`exec=2, warn=0 -> gate=1`) 全部命中。 | **`PASS`** |
| **`TASK-02`** | `v1.0.4` 中 `./run.sh all` 虽捕获 `rc_tsan`（`8`），但最后 `if` 仅判基础门禁导致 `all` 退出 `0`，易使调用者误以为 TSan 全绿 | 1. 保留 `TSAN_CTEST_RAW_EXIT=8` 与 [`p0_12_tsan_ctest.log`](tests/phase0/reports/p0_12_tsan_ctest.log) 全量原始 `libarchive`/`libc` 告警（0 suppression）；<br>2. 拆分 `./run.sh base`（5 项基础门禁全绿返回 `0`，明确注明未运行 TSan）与 `./run.sh all`（调用 `evaluate_pipeline_status()` 输出 [`p0_12_pipeline_summary.log`](tests/phase0/reports/p0_12_pipeline_summary.log)）；<br>3. 固化三态退出语义：**`0` = `ALL_GREEN`**（基础门禁全 `0` 且 TSan=`0`）；**`20` = `PARTIAL_KNOWN_TSAN_RISK`**（基础门禁全 `0` 且 CTest 日志严格校验仅 `#10 P0_07_LocaleGuardAndThreads` 因 `archive_time.c`/`libc` TZ 告警失败）；**`1` = `FAIL`**；<br>4. `./run.sh selftest` 第 `4`–`7` 项自动化回归三态分支 (`0`/`20`/`1`/`1`) 全部通过，同步 [`README.md`](README.md)、[`QUALITY_PIPELINE_REPORT.md`](tests/phase0/reports/QUALITY_PIPELINE_REPORT.md) 与 [`PHASE0_RESULTS.md`](docs/05-quality/PHASE0_RESULTS.md)。 | **`PASS`** |
| **`TASK-03`** | `P0-07` 与 `0.1` 设计文档在多 `Context` 并发、ZIP 头部 Mutex 归属及 `tzset()` 效果的表述上存在跨文档口径不一致 | 统一校准 [`P0_07_RISK_CLOSURE_REPORT.md`](tests/phase0/reports/P0_07_RISK_CLOSURE_REPORT.md)、[`CORE_SKELETON_DESIGN.md`](docs/01-architecture/CORE_SKELETON_DESIGN.md)、[`RESOURCE_AND_CONCURRENCY.md`](docs/03-security/RESOURCE_AND_CONCURRENCY.md) 与 [`BACKEND_SYSTEM.md`](docs/02-engine/BACKEND_SYSTEM.md)：<br>1. **明确 `0.1` 并发契约：** **`0.1 Core Skeleton` 仅支持单线程/外部串行调用，明确不支持多个 `arcx_context` 并发执行 ZIP 头部操作**（避免在缺乏 `arcx_zip_tz_mutex` 时越界承诺）；<br>2. **严禁夸大未验证机制：** 明确 `tzset()` 进程启动预热保持 **`TO_VALIDATE`**，**不等于消除所有 `libc` 时区缓存竞态**；<br>3. **明确 `0.2+` 并发解锁架构与升级门禁（`PLANNED`/`TO_VALIDATE`）：** `arcx_zip_tz_mutex`（依托 `platform/` OS 互斥原语：`pthread_mutex_t`/`SRWLOCK`）实际归属 **`Backend Manager`（`libarchive` 适配器全局单例）**，保护范围严格限定为 ZIP 格式的 `archive_read_next_header()` 与 `archive_write_header()`（不覆盖payload `data_block` I/O 或 `tar`/`pax`），且必须在 `tzset()` 实验与 `arcx_zip_tz_mutex` 8 线程 TSan 实验双零告警通过后方可解锁；<br>4. **宿主契约（`DECIDED`）：** 宿主进程在 `libarcx` 生命周期内不得并发修改 `TZ` 与 `LC_CTYPE`。 | **`PASS`** *(契约对齐完成；TSan 运行态验证归属 `0.2+` `TO_VALIDATE`)* |
| **`TASK-04`** | 需在最终代码/脚本改动后完整重跑全套 Linux 通道并保留日志、退出码、工具版本与环境 | 在 Linux 主验证机完成 `./run.sh selftest`（`7/7`, `exit=0`）、`./run.sh base`（`5/5`, `exit=0`）与 `./run.sh all`（GCC `16/16 exit=0`、Clang `16/16 exit=0`、ASan+UBSan `16/16 exit=0`、`clang-tidy` `103` Annex-K/`0` actionable `exit=0`、`exitcheck exit=8!=0 -> PASS`、TSan `15/16` + `P0_07` unmasked `4 warnings` `exit=8`，总控退出 **`20`**），原始日志全量留存。本轮未修改任何 Windows 代码或 `.ps1` 脚本，Windows 11 实机证据（`12/12 RC=0`）继续有效。 | **`PASS`** *(base/selftest全绿；`all` 如实返回 `PARTIAL` 退出码 `20`)* |
| **`TASK-05`** | 同步全部版本文档、保留 `v1.0.4` 历史报告并产出完整复审交付物 | 更新 [`VERSION`](VERSION) (`1.0.5`)、[`README.md`](README.md)、[`CHANGELOG.md`](CHANGELOG.md)、[`docs/PROJECT_STATUS.md`](docs/PROJECT_STATUS.md)、[`docs/ROADMAP.md`](docs/ROADMAP.md)、[`docs/05-quality/PHASE0_RESULTS.md`](docs/05-quality/PHASE0_RESULTS.md)、[`QUALITY_PIPELINE_REPORT.md`](tests/phase0/reports/QUALITY_PIPELINE_REPORT.md)、[`CORE_SKELETON_DESIGN.md`](docs/01-architecture/CORE_SKELETON_DESIGN.md)，新增本报告与 `selftest`/`base` 日志并重算 [`MANIFEST.md`](MANIFEST.md) 与 [`SHA256SUMS.txt`](SHA256SUMS.txt)。 | **`PASS`** |

---

## 2. 修改文件清单（相对 `v1.0.4`）

| 类别 | 文件路径 | 变更性质 |
|---|---|---|
| **脚本与门禁** | [`tests/phase0/p0_12_quality_pipeline/run.sh`](tests/phase0/p0_12_quality_pipeline/run.sh) | 修改（核心：`TASK-01`/`TASK-02`） |
| | [`tests/phase0/p0_12_quality_pipeline/README.md`](tests/phase0/p0_12_quality_pipeline/README.md) | 修改（补充 `selftest`/`base`/`all` 语义） |
| **并发与架构设计** | [`tests/phase0/reports/P0_07_RISK_CLOSURE_REPORT.md`](tests/phase0/reports/P0_07_RISK_CLOSURE_REPORT.md) | 修改（`TASK-03` 并发契约） |
| | [`docs/01-architecture/CORE_SKELETON_DESIGN.md`](docs/01-architecture/CORE_SKELETON_DESIGN.md) | 修改（`0.1` 单线程契约与 `0.2+` 互斥体归属） |
| | [`docs/03-security/RESOURCE_AND_CONCURRENCY.md`](docs/03-security/RESOURCE_AND_CONCURRENCY.md) | 修改（统一 `0.1` 限制与 `0.2+` `TO_VALIDATE` 门禁） |
| | [`docs/02-engine/BACKEND_SYSTEM.md`](docs/02-engine/BACKEND_SYSTEM.md) | 修改（同步引用 `0.1` 单上下文与 `0.2+` 互斥门禁） |
| **状态与交付文档** | [`VERSION`](VERSION) | 修改（`1.0.4` → `1.0.5`） |
| | [`README.md`](README.md) | 修改（更新版本入口与 `P0-12` 状态说明） |
| | [`CHANGELOG.md`](CHANGELOG.md) | 修改（新增 `[1.0.5]` 条目） |
| | [`docs/PROJECT_STATUS.md`](docs/PROJECT_STATUS.md) | 修改（更新至 `v1.0.5`） |
| | [`docs/ROADMAP.md`](docs/ROADMAP.md) | 修改（对齐 `0.1` 准入与 `0.2+` TSan 门禁） |
| | [`docs/05-quality/PHASE0_RESULTS.md`](docs/05-quality/PHASE0_RESULTS.md) | 修改（`v1.0.5` 状态矩阵与报告/日志链接） |
| | [`tests/phase0/reports/QUALITY_PIPELINE_REPORT.md`](tests/phase0/reports/QUALITY_PIPELINE_REPORT.md) | 修改（更新实测数据、`selftest` 与 `0/20/1` 语义） |
| | [`PHASE0_CLOSURE_V1_0_5.md`](PHASE0_CLOSURE_V1_0_5.md) | **新增**（本修订总收口报告） |
| | [`PHASE0_OPEN_ISSUES.md`](PHASE0_OPEN_ISSUES.md) | **新增**（Phase 0 未解决事项正式清单 `OPEN-01`–`OPEN-04`） |
| | [`PHASE1_IMPLEMENTATION_PLAN.md`](PHASE1_IMPLEMENTATION_PLAN.md) | **新增**（`0.1 Core Skeleton` 正式任务拆分 `P1-01`–`P1-06`） |
| | [`docs/README.md`](docs/README.md)、[`API_DESIGN.md`](docs/01-architecture/API_DESIGN.md)、[`ARCHITECTURE.md`](docs/01-architecture/ARCHITECTURE.md)、[`BUILD_AND_ABI_EXPORTS.md`](docs/01-architecture/BUILD_AND_ABI_EXPORTS.md)、[`COMPATIBILITY_MATRIX.md`](docs/04-platform/COMPATIBILITY_MATRIX.md)、[`CROSS_PLATFORM.md`](docs/04-platform/CROSS_PLATFORM.md) | 整改对齐 `v1.0.5` 版本号、并发契约与实测状态 |
| | [`MANIFEST.md`](MANIFEST.md)、[`SHA256SUMS.txt`](SHA256SUMS.txt) | 重新生成 |
| **原始测试日志** | `p0_12_{gcc,clang,asan_ubsan,tsan}_ctest.log`、`p0_12_clang_tidy.log`、`p0_12_exit_propagation.log`、`p0_12_pipeline_summary.log` | 刷新重跑输出 |
| | [`p0_12_selftest.log`](tests/phase0/reports/p0_12_selftest.log)、[`p0_12_base_summary.log`](tests/phase0/reports/p0_12_base_summary.log) | **新增**日志 |
| **未修改基线** | [`PHASE0_CLOSURE_V1_0_4.md`](PHASE0_CLOSURE_V1_0_4.md)、全部 `p0_01`–`p0_11` 源码、`run_windows_checks.ps1` 与 Windows 实机日志 | **原封保留（0 修改）** |

---

## 3. 修改前后关键差异摘要（`v1.0.4` → `v1.0.5`）

1. **`P0-12` `clang-tidy` 错误传播与环境变量隔离（`run.sh`）：**
   - *`v1.0.4`：* `run_clang_tidy()` 内部通过 `if ! clang-tidy ...` 置 `tidy_tool_err=1`，但最后只按 `actionable_warn -ne 0` 返回；若 `clang-tidy` 崩溃或配置错误而未产生非 Annex-K 警告文本，门禁错误退出 `0`（静默放行）。
   - *`v1.0.5`：* 增加二进制查找（`127`）、`.clang-tidy` 配置校验（`--dump-config`）、CMake 失败捕捉及逐文件退出码捕获（首个非零存入 `tidy_tool_err`），通过 `} >"$log" 2>&1` 避免管道子 shell 丢失变量赋值，废除函数内部 `set -e` 重启以免破坏上层 `|| rc=$?` 捕获；要求 `CLANG_TIDY_TOOL_EXEC_EXIT == 0` **且** `ACTIONABLE_NON_ANNEX_K_WARNINGS == 0`，支持 `ARCX_CLANG_TIDY_BIN`/`ARCX_CLANG_TIDY_CFG`/`ARCX_TIDY_FILES`/`ARCX_TIDY_LOG` 用于自动化故障注入自检。
2. **`P0-12` 全量退出码语义（`run.sh`）：**
   - *`v1.0.4`：* `./run.sh all` 记录 `TSAN_CTEST_RAW_EXIT=8`，随后仅判断基础门禁并返回 **`exit 0`**。
   - *`v1.0.5`：* 新增 `./run.sh base`（5 项基础门禁全过返 `0`）与 `evaluate_pipeline_status()`：`ALL_GREEN` 返 `0`；严格校验 `base == PASS` 且 TSan **唯一失败** 为 `^[[:space:]]+10 - P0_07_LocaleGuardAndThreads \(Failed\)$` 且日志含 `archive_time.c` 时返 **`exit 20` (`PARTIAL_KNOWN_TSAN_RISK`)**；其余任意异常返 **`exit 1` (`FAIL`)**。
3. **`0.1` 与 `P0-07` 并发契约对齐：**
   - *`v1.0.4`：* `CORE_SKELETON_DESIGN.md` 同时存在“互斥锁保护共享时间解析”与“独立 `arcx_context` 并发”两类易冲突描述，且未在统一处把 `tzset()` 显式降级为 `TO_VALIDATE`。
   - *`v1.0.5`：* 四份文档统一声明：**`0.1` 禁止多 Context 并发 ZIP 头部操作（单线程/外部串行）**；`tzset()` 不保证消除 `libc` TZ 竞争（`TO_VALIDATE`）；`0.2+` 解锁并发的 `arcx_zip_tz_mutex` 明确归属 **`Backend Manager`（`libarchive` 适配器全局单例）** 且需双 TSan 零告警实证后方可解锁。

---

## 4. 原始测试日志、工具版本与测试环境

### Linux 主验证环境（本轮全部重新执行）

- **操作系统 / 内核：** `Linux sandbox 6.18.58.1-microsoft-standard-WSL2 #1 SMP PREEMPT_DYNAMIC x86_64 GNU/Linux`
- **已安装 Locale：** `C`、`C.utf8`、`POSIX`（**缺失 `en_US.UTF-8`**）
- **工具链版本：**
  - `gcc (GCC) 16.2.1 20260810` / `g++ 16.2.1`
  - `clang version 23.1.5` / `clang++ 23.1.5`
  - `LLVM version 23.1.5` (`clang-tidy`)
  - `cmake version 4.5.1` / `ninja 1.13.2`
  - Third-party `libarchive`: **`3.8.11`** (`ARCHIVE_VERSION_NUMBER=3008011`, tarball SHA-256 `a3dc0872b1b39da34dc18ef1b944f0f11ffd37425d70ae04be679279f1cf43d2`)

| 命令 / 通道 | 原始日志文件 | 实测摘要 | 实测退出码 |
|---|---|---|---:|
| `./run.sh selftest` | [`p0_12_selftest.log`](tests/phase0/reports/p0_12_selftest.log) | `7 / 7` 场景全绿（`exec=127`/`1`/`2` + `0/20/1/1` 状态语义） | **`0`** |
| `./run.sh base` | [`p0_12_base_summary.log`](tests/phase0/reports/p0_12_base_summary.log) | `BASE_GATES_STATUS=PASS`（5 项基础门禁全 `0`） | **`0`** |
| `./run.sh all` -> `gcc` | [`p0_12_gcc_ctest.log`](tests/phase0/reports/p0_12_gcc_ctest.log) | `16 / 16 Passed`（`13.26 sec`） | **`0`** |
| `./run.sh all` -> `clang` | [`p0_12_clang_ctest.log`](tests/phase0/reports/p0_12_clang_ctest.log) | `16 / 16 Passed`（`12.79 sec`） | **`0`** |
| `./run.sh all` -> `asan` | [`p0_12_asan_ubsan_ctest.log`](tests/phase0/reports/p0_12_asan_ubsan_ctest.log) | `16 / 16 Passed`（`17.41 sec`） | **`0`** |
| `./run.sh all` -> `tidy` | [`p0_12_clang_tidy.log`](tests/phase0/reports/p0_12_clang_tidy.log) | `CLANG_TIDY_TOOL_EXEC_EXIT=0`, `103` Annex-K, **`0` actionable** | **`0`** |
| `./run.sh all` -> `exitcheck` | [`p0_12_exit_propagation.log`](tests/phase0/reports/p0_12_exit_propagation.log) | `EXIT_PROPAGATION: PASS (non-zero rc=8)` | **`0`** *(子命令 `ctest rc=8`)* |
| `./run.sh all` -> `tsan` | [`p0_12_tsan_ctest.log`](tests/phase0/reports/p0_12_tsan_ctest.log) | `15 / 16 Passed`（`24.78 sec`），仅 `#10 P0_07` 保留 `4` 条 `libc`/ZIP TZ 告警（2,000 往返 `failures=0`） | **`8`** |
| `./run.sh all` 总控总结 | [`p0_12_pipeline_summary.log`](tests/phase0/reports/p0_12_pipeline_summary.log) | `BASE_GATES_STATUS=PASS`、`OVERALL_PIPELINE_STATUS=PARTIAL_KNOWN_TSAN_RISK` | **`20`** |

### Windows 11 实机独立验证（`v1.0.5` 独立包复跑 `12/12 RC=0`）

- **环境与编译器：** `Microsoft Windows NT 10.0.26300.0` (x64 NTFS, `C:\ARCX-Windows-Test-v1.0.5`), LLVM `clang 23.1.4` + 原生 MSVC `cl` (`14.52.37025`)
- **原始日志：** [`p0_09_windows_env_summary.log`](tests/phase0/reports/p0_09_windows_env_summary.log) (`12/12 RC=0`)、[`p0_09_windows_safety_clang.log`](tests/phase0/reports/p0_09_windows_safety_clang.log)、[`p0_09_windows_safety_msvc_cl.log`](tests/phase0/reports/p0_09_windows_safety_msvc_cl.log)、[`p0_11_windows_dll.log`](tests/phase0/reports/p0_11_windows_dll.log)

---

## 5. 完整复现命令

```bash
# 1. 解压后先校验整包完整性
cd arcx-design-pack
sha256sum -c --quiet SHA256SUMS.txt

# 2. 运行 P0-12 故障注入与退出码语义自检（预期 exit 0, 7/7 Passed）
cd tests/phase0/p0_12_quality_pipeline
./run.sh selftest

# 3. 仅运行 5 项基础质量门禁（预期 exit 0, BASE_GATES_STATUS=PASS）
./run.sh base

# 4. 运行含 TSan 与 SHA-256 校验 libarchive 3.8.11 编译在内的全量流水线
#    如处于离线环境，请提供本地 libarchive-3.8.11.tar.gz 并设置 ARCX_LIBARCHIVE_TARBALL / ARCX_OFFLINE=1
./run.sh all
# 预期退出码：20 (PARTIAL_KNOWN_TSAN_RISK：5 项基础门禁全 0，仅 P0_07 保留已知 libc/ZIP TSan 告警 exit=8)
```

Windows 11（Developer PowerShell for VS / LLVM 环境）：

```powershell
Set-ExecutionPolicy -Scope Process -ExecutionPolicy Bypass
.\tests\phase0\run_windows_checks.ps1
```

---

## 6. 新旧版本 SHA-256 对照

- **旧版本（`v1.0.4` 基线）：**
  - `ARCX-Design-Documents-v1.0.4.zip`：`afc4c3a309dbf9f2b41a2c92450b780fae61fd45bcebcb0adc15fc5f29e36ba5`
  - `ARCX-Design-Documents-v1.0.4/arcx-design-pack/SHA256SUMS.txt`：`3b270aae55edf4b87ba1918dc351e024b7a35092ff149645ee1ecfd60c3e37db`
  - `PHASE0_CLOSURE_V1_0_4.md`（两版本逐字节一致）：`d8ae2d851cea249a8dd5c4036f807c7fcbf10c164f77d53bd319c1f802a81c4c`
- **新版本（`v1.0.5`）：**
  - 包内全文件逐项哈希请以与本文件同批生成的 [`SHA256SUMS.txt`](SHA256SUMS.txt) 及文件清单 [`MANIFEST.md`](MANIFEST.md) 为准（自校验命令：`sha256sum -c --quiet SHA256SUMS.txt`）。
  - 外部打包产物 `ARCX-Design-Documents-v1.0.5.zip` 的 SHA-256 与伴随校验文件 `ARCX-Design-Documents-v1.0.5.zip.sha256` 随交付压缩包同步提供（避免自引用循环哈希）。

---

## 7. 未解决问题与后续阶段入口清单

| 编号 | 类别 | 当前状态与说明 | 阻塞范围 / 计划阶段 |
|---|---|---|---|
| **OPEN-01** | `P0-07` `en_US.UTF-8` 本地缺少 | Linux 验证容器仅内置 `C`/`C.utf8`/`POSIX`；非 C.utf8 UTF-8 glibc locale 运行时行为待覆盖 | 非 `0.1` 阻塞，可在 CI 完整 `locales` 镜像补充 |
| **OPEN-02** | `P0-07` `libarchive` ZIP `mktime`/`localtime_r` 引发 `libc` TSan 竞争 | **未屏蔽、未修改 `libarchive`**（保留原始 TSan `exit=8`/`66` 风险）。**`0.1 Core Skeleton` 以单线程/串行 Context 契约规避该风险；`0.2+` 解锁并发前须按 [`P0_07_RISK_CLOSURE_REPORT.md`](tests/phase0/reports/P0_07_RISK_CLOSURE_REPORT.md) §6 完成 `tzset()` 预热实验与 `arcx_zip_tz_mutex` 8 线程 TSan 双零告警验证（当前 `TO_VALIDATE`）** | `0.1` 采用单上下文串行契约不越界；`0.2+` 并发升级门禁 |
| **OPEN-03** | `P0-10` macOS `APFS` 实卷验证 & `P0-11` `.dylib` | 按指示正式延期（**`DEFERRED`**），不将 `utf8proc` Linux 模拟策略冒充实卷结果 | 后续独立 macOS 实机验证阶段 |
| **OPEN-04** | 项目命名商标/包名核查 & 安全响应渠道 | 暂定名 `ARCX` 与私密漏洞邮箱/Advisory 尚未建立 | 公开仓库发布或正式版前补齐 |

> **收口停止声明：** 上述 `v1.0.5` 修订、回归与校验材料已全部完备，当前严格停止并等待外部独立复审批准，绝不擅自启动 `0.1 Core Skeleton` 正式编码。
