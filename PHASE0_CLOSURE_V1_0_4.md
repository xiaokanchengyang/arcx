# ARCX Phase 0 最终收口与 0.1 前置审查报告（v1.0.4）

> **审查结论状态：** Phase 0 Linux + Windows 实机工程收口完成；**macOS APFS 实卷测试正式延期（`DEFERRED`）**；**尚未冻结正式公共 C API**；**严禁在外部独立审查批准前启动 `0.1 Core Skeleton` 正式编码实现**。

---

## 1. 本轮目标与平台优先级

依据 `ARCX v1.0.4` 指令，本轮聚焦 Linux + Windows 工程基线收口、遗留风险治理、可复现质量流水线建设及 `0.1 Core Skeleton` 模块预设计：
1. **Linux（主要开发与验证平台）：** 完成 GCC 16.2.1、Clang 23.1.5、ASan+UBSan、TSan（SHA-256 校验可复现插桩 `libarchive 3.8.11`）、`clang-tidy` 分类门禁、CTest 及增强版 `P0-10` 路径碰撞矩阵。
2. **Windows（已完成实机证据 + 归档）：** 保留并纳入 Windows 11 NTFS（`Microsoft Windows NT 10.0.26300.0`）LLVM `clang 23.1.4` + 原生 MSVC `cl 19.52.37029` 的 `P0-09` 与 `P0-11` DLL 双编译器全绿实测证据。
3. **macOS（`DEFERRED`）：** APFS 实机卷测试明确延期至后续独立阶段，**不得因此将 `P0-10` 总体标为 `PASS`**（当前拆分记录后总体为 **`PARTIAL`**）。

---

## 2. 本轮五大任务执行明细

### `TASK-01`：文档状态统一（冲突消除，保留实验历史）
- 为所有历史批次报告（`PHASE0_ROUND1_REPORT.md`、`PHASE0_CLOSURE_REPORT.md`、`PHASE0_BATCH2_REPORT.md`、`PHASE0_BATCH3_REPORT.md`、`PHASE0_WINDOWS_REPORT.md`）补充显式历史快照说明，**完整保留原始实验历史不删除**（如明确注明 `PHASE0_BATCH2_REPORT.md` 曾初标 `P0-07` 为 `PASS`，随后因缺 `en_US.UTF-8` 及 TSan `libc mktime` 告警修订为 `PARTIAL`）。
- 统一 `README.md`、`VERSION`、`CHANGELOG.md`、`docs/PROJECT_STATUS.md`、`docs/ROADMAP.md` 与 `docs/05-quality/PHASE0_RESULTS.md` 之间的全部 `P0-01`～`P0-12` 状态及五态枚举（`PASS` / `PARTIAL` / `FAIL` / `NOT_TESTED` / `DEFERRED`）。

### `TASK-02`：`P0-07` ZIP 时间转换与 `libc` TSan 风险收口
- 形成专题风险决策报告：[`tests/phase0/reports/P0_07_RISK_CLOSURE_REPORT.md`](tests/phase0/reports/P0_07_RISK_CLOSURE_REPORT.md)。
- 源码实证：`archive_time.c:80`（`__archive_dos_to_unix` → `mktime`）与 `:102`（`__archive_unix_to_dos` → `localtime_r`）触发未插桩 `libc.so.6` `__tzstring` 全局缓存竞争（`p0_07_locale_tsan.log:1431-1540`）。
- 严格遵守禁令：**未改动 `libarchive 3.8.11` 源码、未屏蔽原始 TSan 告警**。给出三方案深度对比与推荐方案（**Option A** 进程期 `LC_CTYPE`/`TZ` 不可变前置条件 + 单线程 `tzset()` 预热，配合 **Option C** `0.2+` 多线程 ZIP 头部 `arcx_zip_tz_mutex` 隔离）及验证计划。

### `TASK-03`：`P0-10` Linux + Windows 路径规范化收口（总体 `PARTIAL`）
- 更新 [`tests/phase0/reports/PATH_NORMALIZATION_REPORT.md`](tests/phase0/reports/PATH_NORMALIZATION_REPORT.md)，明确拆分**模拟策略测试**与**真实操作系统文件系统测试**：
  - Linux 模拟策略矩阵扩展至 **`20` 用例 × `4` FS 策略 = `80` 项**（新增斜杠折叠后重复目标 `sub//file.bin` vs `sub/file.bin`、混合尾空格点 `sub/evil . `、大小写折叠后文件/目录碰撞 `pkg/sub` vs `PKG/SUB/leaf.txt`），GCC / Clang / ASan+UBSan 全通过；
  - Linux 真实 `ext4`（`P0-08`）与 Windows 11 真实 `NTFS`（`P0-09` 第 6 节：`Readme.md`/`README.MD` `win_err=80`、`café` NFC/NFD `DISTINCT` `win_err=0`）均标记 **`PASS`**；
  - macOS 真实 `APFS` 明确标记 **`DEFERRED`**，故 `P0-10` 总体诚实标记为 **`PARTIAL`**。

### `TASK-04`：`P0-12` 可复现质量流水线加固
- 新增 [`tests/phase0/p0_12_quality_pipeline/prepare_libarchive.sh`](tests/phase0/p0_12_quality_pipeline/prepare_libarchive.sh)，彻底消除对事先手动解压 `/tmp/libarchive-3.8.11` 目录的隐式依赖：固定 `3.8.11` (`ARCHIVE_VERSION_NUMBER=3008011`) 与 SHA-256（`a3dc0872b1b39da34dc18ef1b944f0f11ffd37425d70ae04be679279f1cf43d2`），校验通过后解压至受控本地缓存并核验 `archive.h`；`p0_07_locale/run.sh` 与 `p0_12_quality_pipeline/run.sh` 统一调用。
- 修复了原有 Phase 0 测试源码中 `clang-tidy` 检出的 **真实非 Annex-K 代码缺陷/隐患**（`NullPointerArithm`、`cert.env.InvalidPtr`、`DeadStores`、`unix.StdCLibraryFunctions` 未检 `-1` 句柄、`bugprone-suspicious-realloc-usage`、`bugprone-signed-bitwise`、`implicit-widening-of-multiplication-result`、`Padding`）。
- 完整保留 `clang-tidy` 全量输出（含 GNU `glibc` 不支持的 Annex-K `DeprecatedOrUnsafeBufferHandling` 提示，**零屏蔽**），并新增规则分类统计与非 Annex-K 零容忍门禁及 `p0_12_pipeline_summary.log` 退出码汇总。

### `TASK-05`：`0.1 Core Skeleton` 模块预设计（仅设计，未实现）
- 编写 [`docs/01-architecture/CORE_SKELETON_DESIGN.md`](docs/01-architecture/CORE_SKELETON_DESIGN.md)，完整覆盖全部 10 个核心模块（`Core Context`、`Backend Manager`、`Policy Engine`、`Resource Manager`、`Archive Reader`、`Archive Writer`、`Filesystem Adapter`、`Error Model`、`Progress / Cancellation`、`CLI Layer`）的职责、无环依赖 DAG、线程安全边界、资源所有权、错误与取消/超时传播、以及四层能力声明与运行时非降级执行契约。

---

## 3. `P0-01`～`P0-12` 最终统一状态矩阵（v1.0.4）

| 编号 | 验证项目 | Linux | Windows | macOS | 总体状态 |
|---|---|---|---|---|---|
| `P0-01` | 构建环境与最小 C11 验证 | `PASS` | — | — | **`PASS`** |
| `P0-02` | `libarchive 3.8.11` 核心格式读写边界 | `PASS` | — | — | **`PASS`** |
| `P0-03` | 过滤器、多线程与解压内存限制边界 | `PASS` *(实证 A+C 缺口)* | — | — | **`PASS`** |
| `P0-04` | 外部程序回退源码审计与双锁 `strace` | `PASS` | — | — | **`PASS`** |
| `P0-05` | ZIP 加密及压缩方法双向互操作 | `PASS` | — | — | **`PASS`** |
| `P0-06` | 取消、超时、错误粒度与 `.tar.gz` 完整性 | `PASS` *(含 `TASK-01`)* | — | — | **`PASS`** |
| `P0-07` | Locale 防护与多线程 TSan 风险评估 | `PARTIAL` *(缺 `en_US.UTF-8` & ZIP `libc` TSan)* | — | — | **`PARTIAL`** |
| `P0-08` | POSIX 安全写盘与压缩输入竞态防护 | `PASS` | — | — | **`PASS`** |
| `P0-09` | Windows 文件安全、长路径、Junction 与文件锁 | — | `PASS` (`clang` + `cl`) | — | **`PASS`** |
| `P0-10` | 路径规范化与碰撞模型（模拟 + 真卷拆分） | `PASS` *(20×4 模拟 + ext4)* | `PASS` *(Win11 NTFS)* | `DEFERRED` *(APFS 实卷延期)* | **`PARTIAL`** |
| `P0-11` | C11 / C++17 ABI 与导出宏原型（未冻结正式 API） | `PASS` (`.so`/`.a`) | `PASS` (`.dll`/`.lib`) | `DEFERRED` *(dylib)* | **`PASS`** *(Linux+Win 核心目标齐备)* |
| `P0-12` | 统一质量流水线与可复现校验 | `PARTIAL` *(TSan 保留 `P0-07` `rc=8`)* | `PASS` *(独立 `.ps1` `12/12` `rc=0`)* | `DEFERRED` | **`PARTIAL`** |

---

## 4. 完整独立复现命令

### Linux 质量流水线与重点原型复现
```bash
cd tests/phase0/p0_12_quality_pipeline
./run.sh gcc        # GCC 16.2.1 16/16 CTest
./run.sh clang      # Clang 23.1.5 16/16 CTest
./run.sh asan       # Clang ASan + UBSan 16/16 CTest
./run.sh tidy       # clang-tidy 13 文件分类审计（非 Annex-K 必须为 0）
./run.sh exitcheck  # 失败退出码非零传播校验
./run.sh tsan       # 自动校验 SHA-256 解压编译 libarchive 3.8.11 并保留 P0-07 libc TSan 告警
# 或一键全部运行（退出码保留在 tests/phase0/reports/p0_12_pipeline_summary.log）：
./run.sh all
```

### Windows 原生验证复现（需本地 NTFS 短路径，勿在 `\\wsl.localhost\` 下运行）
```powershell
cd C:\ARCX-Windows-Test
powershell -ExecutionPolicy Bypass -File .\run_windows_checks.ps1
```

---

## 5. 等待外部独立审查

本包已完成全部 `ARCX v1.0.4` 收口任务。**当前停止于审查门禁，等待外部独立审查批准后，方可开启 `0.1 Core Skeleton` 正式编码。**
