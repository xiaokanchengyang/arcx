# 项目状态（v1.0.5）

截至设计包版本 **1.0.5**（2026-12-05）：

- **项目名称：** ARCX（暂定名称，尚未检查商标、包名、仓库名和域名冲突，`TO_VALIDATE`）。
- **代码实现进度（Phase 1，`ARCX_API_FROZEN == 0` 未冻结）：**
  - **`P1-01A`（`PASS` — 技术验收完成）：** CMake + Ninja 构建系统、Static/Shared/CLI 骨架、4 符号精确白名单审计及 C11/C++17 `find_package`/`pkg-config` 消费验证在 Linux（`GCC`/`Clang`）与 Windows（`MSVC`/`Clang`，GitHub Actions Run `47485478667`）全部 `PASS`（基线 `858f6921`）。
  - **`P1-02A`（`本地全量 PASS` / `GitHub Actions CI NOT_TESTED`）：** 已在分支 `phase1-p1-02a-context-error-cancel` 实现 `arcx_context`、`arcx_error`、跨线程 `arcx_context_request_cancel()` 及 `platform_posix.c`/`platform_win32.c` 基础原语（精确 **30** 符号导出白名单）。本地 Linux（`GCC 16.2.1` / `Clang 23.1.5` / 动静 Toggle / `ASan+UBSan` / 零 suppression `TSan`）与本地 Windows 11（`MSVC 19.52.37029.0` / `LLVM Clang 23.1.4`）均 **`PASS`**（日志见 `tests/phase1/p1_02a_reports/`）；**GitHub Actions 云端 CI 待推送验证（`NOT_TESTED`）**。
  - **`P1-02B`（`arcx_path` + `utf8proc`）及 `P1-03`–`P1-06`（`Backend Manager` / 4-layer probe / `JSON Writer` / `doctor`）：** **`PLANNED`**，尚未开始；未引入 `libarchive`/`utf8proc`，未编写压缩/解压/归档读写业务逻辑。
- **Phase 0 收口、未解决事项与分平台基线：** Linux（主要开发/验证平台）与 Windows 11 NTFS 实机基线已完成闭环；**macOS APFS 与 `.dylib` 实机验证正式延期（`DEFERRED`）**，总索引见 [`PHASE0_CLOSURE_V1_0_5.md`](../../PHASE0_CLOSURE_V1_0_5.md)、[`PHASE0_OPEN_ISSUES.md`](../../PHASE0_OPEN_ISSUES.md)（`OPEN-01`–`OPEN-04`）、[`PHASE0_CLOSURE_V1_0_4.md`](../../PHASE0_CLOSURE_V1_0_4.md)（历史报告）与 [`docs/05-quality/PHASE0_RESULTS.md`](05-quality/PHASE0_RESULTS.md)。
- **Phase 0 实测状态明细（严格遵守五态标记 `PASS` / `PARTIAL` / `FAIL` / `NOT_TESTED` / `DEFERRED`）：**
  - **`P0-01`–`P0-04`（`PASS`）：** 构建环境、核心格式、过滤器/多线程与外部程序双锁守卫完成闭环（`max_codec_memory_bytes` 采用 **方案 A + C**，不实施 `ADR-0011`）。
  - **`P0-05`（`PASS`）：** ZIP 加密读写与第三方互操作验证完成（[`ZIP_COMPRESSION_ENCRYPTION_MATRIX.md`](../../tests/phase0/reports/ZIP_COMPRESSION_ENCRYPTION_MATRIX.md)）；`ZipCrypto` 写入永久 `DISABLED`，首版加密写入保守保持 `DISABLED`。
  - **`P0-06`（`PASS`）：** 取消延迟、错误粒度及 `.tar.gz` 外层 `zlib(15+16)` 旁路完整性验证完成（[`CANCELLATION_AND_ERROR_VALIDATION.md`](../../tests/phase0/reports/CANCELLATION_AND_ERROR_VALIDATION.md)）。
  - **`P0-07`（`PARTIAL`）：** PAX `"C"`/`"POSIX"` locale `SIGSEGV` 防护已闭环（0 `setlocale()`）；宿主缺 `en_US.UTF-8` 且插桩 TSan 如实保留 `libarchive 3.8.11` ZIP `mktime()`/`localtime_r()` 在 `libc` 时区缓存的告警（不屏蔽），保持 `PARTIAL`。已统一 **`0.1` 不支持多 Context 并发 ZIP 头部**、`tzset()` 预热不等于消除竞态（`TO_VALIDATE`）、宿主禁止并发改 `TZ`/`LC_CTYPE` 及 `0.2+` `arcx_zip_tz_mutex` 升级门禁，详见 [`P0_07_RISK_CLOSURE_REPORT.md`](../../tests/phase0/reports/P0_07_RISK_CLOSURE_REPORT.md)。
  - **`P0-08`（`PASS`）：** POSIX 全 `dirfd` 相对安全解压原型与 10 类攻击 / 3 类压缩竞态验证通过（GCC/Clang/ASan+UBSan；[`POSIX_SAFE_EXTRACTION_VALIDATION.md`](../../tests/phase0/reports/POSIX_SAFE_EXTRACTION_VALIDATION.md)）。
  - **`P0-09`（`PASS`）：** Windows 11 NTFS 实机验证通过（LLVM `clang 23.1.4` + 原生 MSVC `cl 19.52.37029` 双通 `RC=0`；UTF-16、`\\?\` 357 字符长路径、12 条保留名/尾点规则、无特权 `FSCTL_SET_REPARSE_POINT` Junction 拦截、`MoveFileExW` `ERROR_ACCESS_DENIED (5)`/`CreateFileW` `ERROR_SHARING_VIOLATION (32)`；见 [`WINDOWS_SAFETY_AND_NTFS_VALIDATION.md`](../../tests/phase0/reports/WINDOWS_SAFETY_AND_NTFS_VALIDATION.md)）。
  - **`P0-10`（`PARTIAL`）：** Linux 端 20 组 × 4 FS 策略模拟矩阵 **`PASS`**（`utf8proc 2.12.0`）、Linux `ext4` 与 Windows 11 真实 `NTFS` 卷（大小写碰撞 `win_err=80`、NFC/NFD `DISTINCT` `win_err=0`）均 **`PASS`**；**macOS `APFS` 实卷验证已明确 `DEFERRED`**，故总体维持 `PARTIAL`（禁止总体标 `PASS`；见 [`PATH_NORMALIZATION_REPORT.md`](../../tests/phase0/reports/PATH_NORMALIZATION_REPORT.md)）。
  - **`P0-11`（`PASS`）：** Linux ELF `.so`/`.a` 与 Windows `.dll`/`.lib`（`COFF-x86-64`、`llvm-readobj --coff-exports` 严格 9 符号）C11/C++17 ABI 原型全通过（macOS `.dylib` `DEFERRED`；**不冻结正式公共 ABI**；见 [`ABI_PROTOTYPE_REPORT.md`](../../tests/phase0/reports/ABI_PROTOTYPE_REPORT.md)）。
  - **`P0-12`（`PARTIAL`）：** 完成可复现跨工具链质量流水线（`prepare_libarchive.sh` SHA-256 校验消除 `/tmp` 隐式依赖；`clang-tidy` 修复为工具执行状态 + 非 Annex-K 分类双重门禁零屏蔽；明确区分 `ALL_GREEN=0` / `PARTIAL_KNOWN_TSAN_RISK=20` / `FAIL=1` 与 `./run.sh base=0`，附 7 项故障注入/语义 `selftest` 全绿；Windows 独立 `.ps1` `12/12` `RC=0`；TSan 如实保留 `P0-07` `libc` 告警 `exit=8`；见 [`QUALITY_PIPELINE_REPORT.md`](../../tests/phase0/reports/QUALITY_PIPELINE_REPORT.md)）。
- **未冻结与准入红线：** 在外部独立审查批准前，**不冻结最终公共 C API**、**不实施 `ADR-0011`**、**不进入 `0.1` 正式业务编码**。
- **安全响应渠道：** 尚未配置正式私密漏洞接收邮箱或 Advisory 渠道（`PLANNED`）。
