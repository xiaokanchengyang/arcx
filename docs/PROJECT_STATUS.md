# 项目状态（v1.0.3）

截至设计包版本 **1.0.3**（2026-12-05）：

- **项目名称：** ARCX（暂定名称，尚未检查商标、包名、仓库名和域名冲突，`TO_VALIDATE`）。
- **代码实现：** 尚未进入 `0.1` 业务编码；已完成 **Phase 0 Linux（第一至三批）及真实 Windows 11 NTFS（`P0-09`、`P0-11` DLL）验证与风险收口**，详见 [`tests/phase0/`](../../tests/phase0)、[`PHASE0_WINDOWS_REPORT.md`](../../PHASE0_WINDOWS_REPORT.md) 与 [`docs/05-quality/PHASE0_RESULTS.md`](05-quality/PHASE0_RESULTS.md)。
- **Phase 0 实测状态明细（严格遵守不夸大 `PARTIAL`）：**
  - **`P0-01`–`P0-04`（`PASS`）：** 构建环境、核心格式、过滤器/多线程与外部程序双锁守卫完成闭环（`max_codec_memory_bytes` 采用 **方案 A + C**，暂缓 `ADR-0011`）。
  - **`P0-05`（`PASS`）：** ZIP 加密读写与第三方互操作验证完成（[`ZIP_COMPRESSION_ENCRYPTION_MATRIX.md`](../../tests/phase0/reports/ZIP_COMPRESSION_ENCRYPTION_MATRIX.md)）；`ZipCrypto` 写入永久 `DISABLED`，首版加密写入保守保持 `DISABLED`。
  - **`P0-06`（`PASS`，含 `TASK-01` 收口）：** 取消延迟、错误粒度及 `.tar.gz` 外层 `zlib(15+16)` 旁路完整性验证完成（[`CANCELLATION_AND_ERROR_VALIDATION.md`](../../tests/phase0/reports/CANCELLATION_AND_ERROR_VALIDATION.md)）。
  - **`P0-07`（`PARTIAL`，含 `TASK-02`/`TASK-03` 收口）：** `TASK-02` 已解决 `"C"`/`"POSIX"` locale PAX `SIGSEGV`（0 `setlocale()`），但宿主缺 `en_US.UTF-8` 且插桩 TSan 如实保留 ZIP `mktime()` 在 `libc` 时区缓存的 3 条竞态告警（CTest 退出码 8；[`LOCALE_AND_PATH_ENCODING.md`](../../tests/phase0/reports/LOCALE_AND_PATH_ENCODING.md)）。
  - **`P0-08`（`PASS`）：** POSIX 全 `dirfd` 相对安全解压原型与 10 类攻击 / 3 类压缩竞态验证通过（GCC/Clang/ASan+UBSan；[`POSIX_SAFE_EXTRACTION_VALIDATION.md`](../../tests/phase0/reports/POSIX_SAFE_EXTRACTION_VALIDATION.md)）。
  - **`P0-09`（`PASS`）：** Windows 11 NTFS 实机验证完成（LLVM `clang 23.1.4` + 原生 MSVC `cl 19.52.37029` 双通 `RC=0`；UTF-16、`\\?\` 357 字符长路径、12 条保留名/尾点规则、无特权 `FSCTL_SET_REPARSE_POINT` Junction 拦截、`MoveFileExW` `ERROR_ACCESS_DENIED (5)`/`CreateFileW` `ERROR_SHARING_VIOLATION (32)` 实证；见 [`WINDOWS_SAFETY_AND_NTFS_VALIDATION.md`](../../tests/phase0/reports/WINDOWS_SAFETY_AND_NTFS_VALIDATION.md)）。
  - **`P0-10`（`PARTIAL`）：** 基于 `utf8proc 2.12.0`（MIT，`358 KB`）完成 Linux 逻辑矩阵（[`PATH_NORMALIZATION_REPORT.md`](../../tests/phase0/reports/PATH_NORMALIZATION_REPORT.md)）并**补齐真实 Windows NTFS 卷验证**（大小写碰撞 `win_err=80`、NFC/NFD `DISTINCT` `win_err=0`），待 macOS APFS 真实卷复测。
  - **`P0-11`（`PASS`）：** 完成 Linux ELF `.so`/`.a` 与 Windows `.dll`/`.lib` 双平台 C11/C++17 ABI 原型（不冻结正式 API；[`ABI_PROTOTYPE_REPORT.md`](../../tests/phase0/reports/ABI_PROTOTYPE_REPORT.md)、[`p0_11_windows_dll.log`](../../tests/phase0/reports/p0_11_windows_dll.log)）。
  - **`P0-12`（`PARTIAL`）：** 建成统一 CMake/CTest/GCC/Clang/ASan+UBSan/TSan/`clang-tidy` 流水线（[`QUALITY_PIPELINE_REPORT.md`](../../tests/phase0/reports/QUALITY_PIPELINE_REPORT.md)）；Linux GCC/Clang/ASan+UBSan 16/16 全过，TSan 保留 `P0-07` `libc` 告警（15/16）；Windows 端当前由独立 `run_windows_checks.ps1` 覆盖（待 `0.1` 正式并入跨平台 CI CTest）。
- **架构决策现状：** `max_codec_memory_bytes` 已确认按 `A + C` 执行（拒绝无法提供硬保证的操作，`ADR-0011` 不批准正式编码）；`P0-05`–`P0-08` 实测缺陷边界已回写相关设计文档。
- **未冻结边界：** 在 [`docs/05-quality/PHASE0_VALIDATION.md`](05-quality/PHASE0_VALIDATION.md) 前置门禁全部通过前，**不冻结最终公共 C API**，也不进入 `0.1` 正式业务编码。
- **安全响应渠道：** 尚未配置正式私密漏洞接收邮箱或 Advisory 渠道（`PLANNED`）。
