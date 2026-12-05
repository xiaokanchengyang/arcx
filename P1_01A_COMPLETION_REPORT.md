# ARCX `P1-01A`（Core Build Infrastructure）交付与验证报告（含 `P1-01A-R1` 修订）

- **开发分支：** `phase1-p1-01a-build-system`
- **Phase 0 基线：** `phase0-v1.0.5` (`39733fd2bd310f8f2ada19962a64faf311a23f23`)
- **R1 修订来源：** 基于 `cdcef196683ba453d76bb286770c707824d58c9c` 与 GitHub Actions Run [`47483344066`](https://github.com/xiaokanchengyang/arcx-/actions/runs/47483344066) 实际反馈执行小范围修订
- **公共 C API 状态：** **`UNFROZEN`（`ARCX_API_FROZEN == 0`，`0.1.0-dev`）**
- **范围严守确认：** 仅交付构建基础设施、双目标导出体系、`0.1.0-dev` 版本占位、CLI 最小 `--version` 骨架、安装与消费者验证及最小 CI 配置；**零** Context/Path/Backend/JSON/doctor/formats/读写压缩/多 Context ZIP 代码，未实施 `P1-02`。

---

## 1. 交付文件与源码改动说明（含 `P1-01A-R1` 变更）

| 文件路径 | 职责与 R1 修订说明 |
|---|---|
| [`CMakeLists.txt`](CMakeLists.txt) | 顶层 C11 构建工程；**`R1` 新增**仅测试期构建、不安装的 `test_export_visibility_shared` 目标（验证隐藏符号剔除，生产 `libarcx` 不混入测试符号） |
| [`cmake/ArcxCompilerWarnings.cmake`](cmake/ArcxCompilerWarnings.cmake) | 区分 GNU/Clang（`-Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror=implicit-function-declaration -Werror`）与 MSVC/clang-cl（`/W4 /WX /utf-8`）编译告警 |
| [`cmake/ArcxSanitizers.cmake`](cmake/ArcxSanitizers.cmake) | `ARCX_SANITIZER` (`NONE` / `ASAN_UBSAN` / `TSAN`) 构建期插桩机制（仅建机制，完整体系归 `P1-06`） |
| [`cmake/ArcxDependencies.cmake`](cmake/ArcxDependencies.cmake) | `ARCX_DEPENDENCY_MODE=SYSTEM|PORTABLE` 与 `ARCX_ENABLE_LIBARCHIVE|UTF8PROC|ZLIB`（全部默认 `OFF` 延迟至 `P1-02`/`P1-03`；严禁静默联网下载） |
| [`cmake/arcxConfig.cmake.in`](cmake/arcxConfig.cmake.in)、[`cmake/arcx.pc.in`](cmake/arcx.pc.in) | 安装期包配置：`arcxConfig.cmake` 在导入期合成 `arcx::libarcx`；`arcx.pc` 采用 `${pcfiledir}` 相对路径支持任意 `--prefix` |
| [`include/arcx/export.h`](include/arcx/export.h)、[`include/arcx/version.h`](include/arcx/version.h) | 导出宏与 **`0.1.0-dev` UNFROZEN** 版本查询占位（无 `libarchive`/平台句柄） |
| [`src/libarcx/libarcx.map`](src/libarcx/libarcx.map)、[`src/libarcx/core/version.c`](src/libarcx/core/version.c) | **`R1` 清理**：`src/libarcx/core/version.c` 移除无意义的 `arcx_internal_build_marker()` 调用，`arcx_abi_is_frozen()` 直接返回 `ARCX_API_FROZEN`；仅保留 4 个正式公开函数并由 `.map` 严格白名单控制 |
| [`tests/unit/hidden_symbol_fixture.c`](tests/unit/hidden_symbol_fixture.c) | **`R1` 新增**独立隐藏符号测试夹具（定义非导出 `arcx_internal_build_marker`，仅编入 `test_export_visibility_shared`） |
| [`src/cli/main.c`](src/cli/main.c)、[`tests/unit/test_version_build.c`](tests/unit/test_version_build.c)、[`tests/consumer_smoke/`](tests/consumer_smoke/CMakeLists.txt) | CLI `--version` 骨架、单元自检与独立 `find_package(arcx CONFIG REQUIRED)` C11/C++17 消费端 |
| [`scripts/verify_pe_exports.ps1`](scripts/verify_pe_exports.ps1) | **`R1` 新增** Windows PE 导出精确 4 符号白名单审计脚本（精确匹配 `arcx_abi_is_frozen`, `arcx_get_version_info`, `arcx_version_numbers`, `arcx_version_string` 且零 `arcx_internal_build_marker`，CI 与本地 `.ps1` 共用同一脚本） |
| [`.github/workflows/ci.yml`](.github/workflows/ci.yml) | **`R1` 修订**：Windows Clang Job 在 `msvc-dev-cmd` 后显式安装固定 **LLVM `23.1.4`**（兼容回退 `22.1.8`），校验 `clang`/`clang++` 来自同一安装目录且主版本 `>= 22` 并打印版本；Linux & Windows 均启用 `arcx.dll`/`libarcx.so` + `test_export_visibility` 严格 4 符号白名单审计 |
| [`scripts/verify_p1_01a_linux.sh`](scripts/verify_p1_01a_linux.sh)、[`scripts/verify_p1_01a_windows.ps1`](scripts/verify_p1_01a_windows.ps1) | Linux（`diff -u` 4 符号精确白名单）与 Windows（调用 `verify_pe_exports.ps1`）本地全项验证脚本 |

---

## 2. 实际测试执行与验收矩阵

### 2.1 Linux 验证（本轮全部真实执行并留存原始日志）

- **工具环境：** `gcc 16.2.1`、`clang 23.1.5`、`cmake 4.5.1`、`ninja 1.13.2`、`binutils (nm)`、`pkg-config`
- **执行结果：**

| 检查通道 | 原始日志 | 实测结论 |
|---|---|---|
| **GCC 16.2.1**（`Ninja` + `-std=c11 -Werror` + `libarcx.so`/`libarcx.a`/`arcx` + `CTest 3/3` + `nm -D` + `cmake --install` + 独立 `find_package` C11/C++17 × 6 + `ARCX_USE_STATIC_LIBS=ON` + `pkg-config`） | [`p1_01a_linux_gcc.log`](tests/phase1/p1_01a_reports/p1_01a_linux_gcc.log) | **`PASS`** (`EXPORTED_ARCX_SYMBOL_COUNT=4`, 0 内部符号泄漏, `LANE_GCC_STATUS=PASS`) |
| **Clang 23.1.5**（同上全流程） | [`p1_01a_linux_clang.log`](tests/phase1/p1_01a_reports/p1_01a_linux_clang.log) | **`PASS`** (`EXPORTED_ARCX_SYMBOL_COUNT=4`, 0 内部符号泄漏, `LANE_CLANG_STATUS=PASS`) |
| **单模式开关**（单独 `STATIC=ON/SHARED=OFF` 与 `SHARED=ON/STATIC=OFF` 安装及 `find_package`） | 直接终端执行（`SINGLE_MODE_TOGGLES=PASS`） | **`PASS`** |
| **`ARCX_SANITIZER=ASAN_UBSAN`**（Clang `-fsanitize=address,undefined` CTest `3/3`） | [`p1_01a_linux_asan_mechanism.log`](tests/phase1/p1_01a_reports/p1_01a_linux_asan_mechanism.log) | **`PASS`** (`ASAN_MECHANISM_CHECK=PASS`) |
| **范围与接口红线扫描**（`include/` 零后端/平台头，`src/` 零禁止 API） | [`p1_01a_boundary_audit.log`](tests/phase1/p1_01a_reports/p1_01a_boundary_audit.log) | **`PASS`** (`BOUNDARY_AUDIT=PASS`) |

### 2.2 Windows 实机验证（保留 `P1-01A` 原始日志 + 归档 `R1` 实测）与 GitHub Actions 状态

- **Windows 工具环境（[p1_01a_r1_win_summary.log](tests/phase1/p1_01a_reports/p1_01a_r1_win_summary.log)）：** `Microsoft Windows NT 10.0.26300.0` (x64 NTFS, `C:\ARCX-Windows-Test-P1-01A`)、`MSVC cl 19.52.37029.0`、LLVM `clang/clang++ 23.1.4`、`lld-link`、`llvm-readobj`、`dumpbin`、`cmake`、`ninja`

| 平台 / 通道 | 证据 / 链接 | 状态 | 实测结论与说明 |
|---|---|---|---|
| **Windows MSVC `cl 19.52.37029.0`（R1 实跑）** | [`p1_01a_r1_win_msvc.log`](tests/phase1/p1_01a_reports/p1_01a_r1_win_msvc.log)、[`p1_01a_r1_win_summary.log`](tests/phase1/p1_01a_reports/p1_01a_r1_win_summary.log)（原日志保留：`p1_01a_win_msvc.log`） | **`PASS`** | `CONFIGURE=0`, `BUILD=0`, `CTEST=0 (3/3)`, `arcx.dll_EXPORT_RC=0`, `test_export_visibility.dll_EXPORT_RC=0` (`PE_EXPORT_WHITELIST=PASS 4/4`), `INSTALL=0`, `8/8` 消费端 `PASS` |
| **Windows LLVM `clang 23.1.4`（R1 实跑）** | [`p1_01a_r1_win_clang.log`](tests/phase1/p1_01a_reports/p1_01a_r1_win_clang.log)、[`p1_01a_r1_win_summary.log`](tests/phase1/p1_01a_reports/p1_01a_r1_win_summary.log)（原日志保留：`p1_01a_win_clang.log`） | **`PASS`** | `CONFIGURE=0`, `BUILD=0`, `CTEST=0 (3/3)`, `arcx.dll_EXPORT_RC=0`, `test_export_visibility.dll_EXPORT_RC=0` (`PE_EXPORT_WHITELIST=PASS 4/4`), `INSTALL=0`, `8/8` 消费端 `PASS` |
| **GitHub Actions 上次运行（Commit `cdcef19`）** | [Run `47483344066`](https://github.com/xiaokanchengyang/arcx-/actions/runs/47483344066) | **`FAIL`（Windows Clang 阻塞，已定位修复）** | 外部复审确认 Windows Runner 默认 `Clang 20.1.8` 触发 VS STL `STL1000: Unexpected compiler version, expected Clang 22 or newer`；R1 已将 Windows Clang Job 固定升级至 LLVM `23.1.4` (`22+`) |
| **GitHub Actions `P1-01A-R1` 新矩阵（Linux GCC / Linux Clang / Windows MSVC / Windows Clang）** | 工作流 [`.github/workflows/ci.yml`](.github/workflows/ci.yml) | **`PENDING_RE_RUN`（待推送后取得新 Run URL）** | 推送本分支最新修订 Commit 后，需据最新 Actions 4 平台实测记录回填 Run URL 与各 Job 终态 |
| **macOS** | — | **`DEFERRED`** | 延续 `OPEN-03` 规划 |

---

## 3. 未解决问题清单

1. **待取得 `P1-01A-R1` GitHub Actions 4 平台实跑结果与 Run URL：** 推送 `R1` 提交后需验证 `Linux GCC`、`Linux Clang`、`Windows MSVC`、`Windows Clang` 全绿通过并回填最新 Actions Run URL 与 Commit SHA。
2. **Windows 第三方依赖定位方案（阻塞 `P1-02`/`P1-03`，不阻塞 `P1-01A`）：** Windows 下 `utf8proc` 与 `libarchive` 获取方式按计划在 `P1-02`/`P1-03` 引入依赖前落定（参见 `cmake/ArcxDependencies.cmake` 与 `PRE_P1_01_REVIEW.md` §8）。
3. **延续 Phase 0 开放问题（见 [`PHASE0_OPEN_ISSUES.md`](PHASE0_OPEN_ISSUES.md)）：** `OPEN-01`（缺 `en_US.UTF-8`）、`OPEN-02`（`0.2+` ZIP 并发 TSan 门禁；`0.1` 保持单上下文严禁并发 ZIP 头部）、`OPEN-03`（macOS APFS & `.dylib` `DEFERRED`）、`OPEN-04`（命名与安全渠道）。
