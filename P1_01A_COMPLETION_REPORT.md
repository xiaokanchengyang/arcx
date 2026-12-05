# ARCX `P1-01A`（Core Build Infrastructure）交付与验证报告

- **开发分支：** `phase1-p1-01a-build-system`
- **基线来源：** `phase0-v1.0.5` (`39733fd2bd310f8f2ada19962a64faf311a23f23`)
- **公共 C API 状态：** **`UNFROZEN`（`ARCX_API_FROZEN == 0`，`0.1.0-dev`）**
- **范围严守确认：** 仅交付构建基础设施、双目标导出体系、`0.1.0-dev` 版本占位、CLI 最小 `--version` 骨架、安装与消费者验证及最小 CI 配置；**零** Context/Path/Backend/JSON/doctor/formats/读写压缩/多 Context ZIP 代码，未实施 `P1-02`。

---

## 1. 交付文件与源码改动说明

| 文件路径 | 职责与实现说明 |
|---|---|
| [`CMakeLists.txt`](CMakeLists.txt) | 顶层构建工程：强制 `CMake 3.20+`、严格 `C11`（`C_STANDARD_REQUIRED ON`、`C_EXTENSIONS OFF`）、全局禁 `CMAKE_WINDOWS_EXPORT_ALL_SYMBOLS`；定义 `arcx::libarcx_shared`、`arcx::libarcx_static`、`arcx::libarcx`、`arcx::cli`；实现 `GNUInstallDirs` + `CMakePackageConfigHelpers` + 可重定位 `${pcfiledir}` `arcx.pc` 安装Rules |
| [`cmake/ArcxCompilerWarnings.cmake`](cmake/ArcxCompilerWarnings.cmake) | 区分 GNU/Clang（`-Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror=implicit-function-declaration -Werror`）与 MSVC/clang-cl（`/W4 /WX /utf-8`）编译告警 |
| [`cmake/ArcxSanitizers.cmake`](cmake/ArcxSanitizers.cmake) | `ARCX_SANITIZER` (`NONE` / `ASAN_UBSAN` / `TSAN`) 构建期插桩机制（仅建机制，完整体系归 `P1-06`） |
| [`cmake/ArcxDependencies.cmake`](cmake/ArcxDependencies.cmake) | `ARCX_DEPENDENCY_MODE=SYSTEM|PORTABLE` 与 `ARCX_ENABLE_LIBARCHIVE|UTF8PROC|ZLIB`（全部默认 `OFF` 延迟至 `P1-02`/`P1-03`；严禁静默联网下载） |
| [`cmake/arcxConfig.cmake.in`](cmake/arcxConfig.cmake.in)、[`cmake/arcx.pc.in`](cmake/arcx.pc.in) | 安装期包配置：`arcxConfig.cmake` 在导入期合成 `arcx::libarcx`（`INTERFACE IMPORTED`），支持 `ARCX_USE_STATIC_LIBS` 与自动回退，彻底避开 `install(EXPORT)` 不支持 `ALIAS` 的陷阱；`arcx.pc` 采用 `${pcfiledir}` 相对路径支持任意 `--prefix` 安装 |
| [`include/arcx/export.h`](include/arcx/export.h)、[`include/arcx/version.h`](include/arcx/version.h) | 导出宏与 **`0.1.0-dev` UNFROZEN** 版本查询占位（无 `libarchive`/平台句柄） |
| [`src/libarcx/libarcx.map`](src/libarcx/libarcx.map)、[`src/libarcx/core/version.c`](src/libarcx/core/version.c) | Linux ELF 导出白名单（仅导出 4 个 `arcx_*` 符号 + `local: *;`，含故意隐藏内部函数 `arcx_internal_build_marker` 用于导出审计） |
| [`src/cli/main.c`](src/cli/main.c) | `arcx` 最小 `--version`/`--help` 骨架（仅依赖 `include/arcx/version.h`，其余子命令返回 exit `3`） |
| [`tests/unit/test_version_build.c`](tests/unit/test_version_build.c) | 校验版本号、未冻结标识、`struct_size` 与 `NULL` 防御（覆盖静态 & 动态链接） |
| [`tests/consumer_smoke/`](tests/consumer_smoke/CMakeLists.txt) | 独立消费端工程：通过 `find_package(arcx CONFIG REQUIRED)` 分别测试 `C11` 与 `C++17` 对 `arcx::libarcx`、`arcx::libarcx_shared`、`arcx::libarcx_static` 及 `-DARCX_USE_STATIC_LIBS=ON` 的链接运行 |
| [`.github/workflows/ci.yml`](.github/workflows/ci.yml) | 最小 GitHub Actions 构建工作流（Linux GCC/Clang + Windows MSVC/Clang：configure -> build -> CTest -> ELF/PE 导出审计 -> install -> `find_package` 消费者） |
| [`scripts/verify_p1_01a_linux.sh`](scripts/verify_p1_01a_linux.sh)、[`scripts/verify_p1_01a_windows.ps1`](scripts/verify_p1_01a_windows.ps1) | 本地 Linux 与 Windows CMake+Ninja 全项自动验证脚本 |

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

### 2.2 Windows 实机验证（已真实执行 `CMake + Ninja`）与 GitHub Actions 状态

- **工具环境（[p1_01a_win_summary.log](tests/phase1/p1_01a_reports/p1_01a_win_summary.log)）：** `Microsoft Windows NT 10.0.26300.0` (x64 NTFS, `C:\ARCX-Windows-Test-P1-01A`)、`MSVC cl 19.52.37029.0`、LLVM `clang/clang++ 23.1.4`、`lld-link`、`llvm-readobj`、`dumpbin`、`cmake`、`ninja`

| 平台 / 通道 | 原始日志 | 状态 | 实测结论 |
|---|---|---|---|
| **Windows MSVC `cl 19.52.37029.0`**（`Ninja` + `/std:c11 /W4 /WX` + `arcx.dll` + `arcx_static.lib` + `CTest 3/3` + `llvm-readobj` + `install` + 独立 `find_package` C11/C++17 × 6 + `ARCX_USE_STATIC_LIBS=ON` × 2） | [`p1_01a_win_msvc.log`](tests/phase1/p1_01a_reports/p1_01a_win_msvc.log) *(PowerShell UTF-16LE 原始保留)*、[`p1_01a_win_summary.log`](tests/phase1/p1_01a_reports/p1_01a_win_summary.log) | **`PASS`** | `CONFIGURE=0`, `BUILD=0`, `CTEST=0 (3/3)`, `INSTALL=0`, `has_4_symbols=True`, `internal_leak=False`, 8/8 消费端全部 `PASS` |
| **Windows LLVM `clang 23.1.4`**（`Ninja` + `-std=c11 -Werror` + `arcx.dll` + `arcx_static.lib` + `CTest 3/3` + `llvm-readobj` + `install` + 独立 `find_package` C11/C++17 × 6 + `ARCX_USE_STATIC_LIBS=ON` × 2） | [`p1_01a_win_clang.log`](tests/phase1/p1_01a_reports/p1_01a_win_clang.log)、[`p1_01a_win_summary.log`](tests/phase1/p1_01a_reports/p1_01a_win_summary.log) | **`PASS`** | `CONFIGURE=0`, `BUILD=0`, `CTEST=0 (3/3)`, `INSTALL=0`, `has_4_symbols=True`, `internal_leak=False`, 8/8 消费端全部 `PASS` |
| **GitHub Actions 云端流水线（[`.github/workflows/ci.yml`](.github/workflows/ci.yml)）** | 待分支推送后于 GitHub Actions 实际触发 | **`NOT_TESTED`** | 工作流已就绪，云端 Runner 尚未触发（禁止伪造云端 `PASS`） |
| **macOS** | — | **`DEFERRED`** | 延续 `OPEN-03` 规划 |

---

## 3. 未解决问题清单

1. **GitHub Actions 云端运行记录待触发验证：** `.github/workflows/ci.yml` 已就绪，需推送 `phase1-p1-01a-build-system` 分支后确认云端 Ubuntu + Windows 矩阵实际执行状态。
2. **Windows 第三方依赖定位方案（阻塞 `P1-02`/`P1-03`，不阻塞 `P1-01A`）：** Windows 下 `utf8proc` 与 `libarchive` 获取方式（`vcpkg` / `CMAKE_PREFIX_PATH` / 离线源码）按计划在 `P1-02`/`P1-03` 引入依赖前落定（参见 `cmake/ArcxDependencies.cmake` 与 `PRE_P1_01_REVIEW.md` §8）。
3. **延续 Phase 0 开放问题（见 [`PHASE0_OPEN_ISSUES.md`](PHASE0_OPEN_ISSUES.md)）：** `OPEN-01`（缺 `en_US.UTF-8`）、`OPEN-02`（`0.2+` ZIP 并发 TSan 门禁；`0.1` 保持单上下文严禁并发 ZIP 头部）、`OPEN-03`（macOS APFS & `.dylib` `DEFERRED`）、`OPEN-04`（命名与安全渠道）。
