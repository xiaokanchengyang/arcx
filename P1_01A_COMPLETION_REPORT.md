# ARCX `P1-01A`（Core Build Infrastructure）最终技术验收报告

- **当前状态：** **`技术验收完成（PASS — Linux GCC / Linux Clang / Windows MSVC / Windows Clang 全通过）`**
- **开发分支：** `phase1-p1-01a-build-system`
- **Phase 0 基线：** `phase0-v1.0.5` (`39733fd2bd310f8f2ada19962a64faf311a23f23`)
- **CI 验证对应 Commit SHA：** `b386d0a8a5841700787e94f21aa21fffc216fad5`（`b386d0a8`）
- **最新 GitHub Actions Run：** [`47485478667`](https://github.com/xiaokanchengyang/arcx-/actions/runs/47485478667)（前置故障 Run [`47483344066`](https://github.com/xiaokanchengyang/arcx-/actions/runs/47483344066) 对应 `cdcef19`，已于 `R1` 修复通过）
- **公共 C API 状态：** **`UNFROZEN`（`ARCX_API_FROZEN == 0`，`0.1.0-dev`）**
- **范围严守确认：** 仅交付构建基础设施、双目标导出体系、`0.1.0-dev` 版本占位、CLI 最小 `--version` 骨架、安装与消费者验证及最小 CI 配置；**零** Context/Path/Backend/JSON/doctor/formats/读写压缩/多 Context ZIP 代码，尚未进入 `P1-02`。

---

## 1. 交付文件与源码改动说明（含 `P1-01A-R1` 修订）

| 文件路径 | 职责与说明 |
|---|---|
| [`CMakeLists.txt`](CMakeLists.txt) | 顶层 C11 构建工程（`CMake 3.20+`、`C_STANDARD_REQUIRED ON`、`C_EXTENSIONS OFF`、`CMAKE_WINDOWS_EXPORT_ALL_SYMBOLS OFF`）；定义 `arcx::libarcx_shared`、`arcx::libarcx_static`、`arcx::libarcx`、`arcx::cli`，并新增仅测试期构建、不安装的 `test_export_visibility_shared` 隐藏符号审计夹具 |
| [`cmake/ArcxCompilerWarnings.cmake`](cmake/ArcxCompilerWarnings.cmake) | 区分 GNU/Clang（`-Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror=implicit-function-declaration -Werror`）与 MSVC/clang-cl（`/W4 /WX /utf-8`）编译告警 |
| [`cmake/ArcxSanitizers.cmake`](cmake/ArcxSanitizers.cmake) | `ARCX_SANITIZER` (`NONE` / `ASAN_UBSAN` / `TSAN`) 构建期插桩机制（仅建机制，完整测试体系归 `P1-06`） |
| [`cmake/ArcxDependencies.cmake`](cmake/ArcxDependencies.cmake) | `ARCX_DEPENDENCY_MODE=SYSTEM|PORTABLE` 与 `ARCX_ENABLE_LIBARCHIVE|UTF8PROC|ZLIB`（默认均 `OFF` 延迟至 `P1-02`/`P1-03`；严禁静默联网下载） |
| [`cmake/arcxConfig.cmake.in`](cmake/arcxConfig.cmake.in)、[`cmake/arcx.pc.in`](cmake/arcx.pc.in) | 安装期包配置：`arcxConfig.cmake` 在导入期合成 `arcx::libarcx`；`arcx.pc` 采用 `${pcfiledir}` 相对路径支持任意 `--prefix` |
| [`include/arcx/export.h`](include/arcx/export.h)、[`include/arcx/version.h`](include/arcx/version.h) | 导出宏与 **`0.1.0-dev` UNFROZEN** 版本查询占位（无 `libarchive`/平台句柄） |
| [`src/libarcx/libarcx.map`](src/libarcx/libarcx.map)、[`src/libarcx/core/version.c`](src/libarcx/core/version.c) | Linux ELF 4 符号白名单；`version.c` 清理了无关测试辅助函数，`arcx_abi_is_frozen()` 直接返回 `ARCX_API_FROZEN`，仅含 4 个正式公开函数 |
| [`tests/unit/hidden_symbol_fixture.c`](tests/unit/hidden_symbol_fixture.c) | 独立隐藏符号测试夹具（定义非导出 `arcx_internal_build_marker`，仅编入 `test_export_visibility_shared`） |
| [`src/cli/main.c`](src/cli/main.c)、[`tests/unit/test_version_build.c`](tests/unit/test_version_build.c)、[`tests/consumer_smoke/`](tests/consumer_smoke/CMakeLists.txt) | CLI `--version` 骨架、单元自检与独立 `find_package(arcx CONFIG REQUIRED)` C11/C++17 消费端 |
| [`scripts/verify_pe_exports.ps1`](scripts/verify_pe_exports.ps1) | Windows PE 导出精确 4 符号白名单审计脚本（精确匹配 4 个公开函数且零 `arcx_internal_build_marker`，CI 与本地脚本共用） |
| [`.github/workflows/ci.yml`](.github/workflows/ci.yml) | 四平台最小构建工作流（Linux GCC/Clang + Windows MSVC/Clang：configure -> build -> CTest -> 精确 4 符号 ELF/PE 导出审计 -> install -> `find_package` 消费者） |
| [`scripts/verify_p1_01a_linux.sh`](scripts/verify_p1_01a_linux.sh)、[`scripts/verify_p1_01a_windows.ps1`](scripts/verify_p1_01a_windows.ps1) | Linux 与 Windows 本地全项自动验证脚本 |

---

## 2. 四平台全量验收结果矩阵（本地实测 + GitHub Actions Run [`47485478667`](https://github.com/xiaokanchengyang/arcx-/actions/runs/47485478667)）

### 2.1 GitHub Actions 云端流水线实测（Run ID: `47485478667`, Commit: `b386d0a8`）

- **Actions Run URL：** https://github.com/xiaokanchengyang/arcx-/actions/runs/47485478667

| CI Job | 平台 / 工具链（实际运行版本） | 覆盖内容（Configure / Build / CTest / 白名单审计 / Install / `find_package`） | 状态 |
|---|---|---|---:|
| **`Linux (gcc)`** | `ubuntu-latest` (`gcc` + `Ninja`) | 全流程 + `nm -D` 精确 4 符号 ELF 白名单（`libarcx.so` & `libtest_export_visibility.so`）+ 动/静态及 `ARCX_USE_STATIC_LIBS=ON` 消费端 + `pkg-config` | **`PASS`** |
| **`Linux (clang)`** | `ubuntu-latest` (`clang` + `Ninja`) | 同上全流程 + 精确 4 符号 ELF 白名单 | **`PASS`** |
| **`Windows (msvc)`** | `windows-latest` (`cl` x64 + `Ninja`) | 全流程 + `arcx.dll` / `arcx_static.lib` + `verify_pe_exports.ps1` 精确 4 符号白名单 + `find_package` C11/C++17 | **`PASS`** |
| **`Windows (clang)`** | `windows-latest`（**LLVM `22.1.8`**，`23.1.4` 返 `HTTP 404` 后回退成功） | 全流程 + `arcx.dll` / `arcx_static.lib` + `verify_pe_exports.ps1` 精确 4 符号白名单 + `find_package` C11/C++17 | **`PASS`** |

### 2.2 本地实机验证完整证据（`P1-01A` 与 `R1` 原始日志均完整保留）

| 验证维度 | 实测工具链版本（严格区分） | 原始日志文件 | 状态 |
|---|---|---|---:|
| **Linux GCC** | `gcc 16.2.1` + `cmake 4.5.1` + `ninja 1.13.2` | [`p1_01a_linux_gcc.log`](tests/phase1/p1_01a_reports/p1_01a_linux_gcc.log) | **`PASS`** |
| **Linux Clang** | `clang 23.1.5` + `cmake 4.5.1` + `ninja 1.13.2` | [`p1_01a_linux_clang.log`](tests/phase1/p1_01a_reports/p1_01a_linux_clang.log) | **`PASS`** |
| **Linux ASan+UBSan 构建机制** | `clang 23.1.5` (`-fsanitize=address,undefined`, `3/3`) | [`p1_01a_linux_asan_mechanism.log`](tests/phase1/p1_01a_reports/p1_01a_linux_asan_mechanism.log) | **`PASS`** |
| **Linux 范围红线审计** | 头文件与源树禁止 API 扫描（0 违规） | [`p1_01a_boundary_audit.log`](tests/phase1/p1_01a_reports/p1_01a_boundary_audit.log) | **`PASS`** |
| **Windows 本地 MSVC (`R1`)** | `MSVC cl 19.52.37029.0` + `cmake` + `ninja` + `llvm-readobj` | [`p1_01a_r1_win_msvc.log`](tests/phase1/p1_01a_reports/p1_01a_r1_win_msvc.log)、[`p1_01a_r1_win_summary.log`](tests/phase1/p1_01a_reports/p1_01a_r1_win_summary.log)（原 `cdcef19` 基线保留：`p1_01a_win_msvc.log`） | **`PASS`** |
| **Windows 本地 Clang (`R1`)** | **Windows 本地 LLVM Clang `23.1.4`** + `lld-link` + `llvm-readobj` | [`p1_01a_r1_win_clang.log`](tests/phase1/p1_01a_reports/p1_01a_r1_win_clang.log)、[`p1_01a_r1_win_summary.log`](tests/phase1/p1_01a_reports/p1_01a_r1_win_summary.log)（原 `cdcef19` 基线保留：`p1_01a_win_clang.log`） | **`PASS`** |

---

## 3. LLVM 版本核实与安装包 SHA256 安全评估（`TASK-02`）

1. **实际使用 LLVM Clang 版本严格区分（严禁混淆）：**
   - **Windows 本地实机验证：** 使用用户本机安装的 **LLVM `23.1.4`**（`D:\change\LLVM\bin\clang.exe`）；
   - **GitHub Actions `Windows (clang)` Runner：** 由于 `llvmorg-23.1.4/LLVM-23.1.4-win64.exe` 在 GitHub Releases 下载阶段返回 **`HTTP 404`**，工作流按既定回退策略下载并静默安装 **`LLVM-22.1.8-win64.exe`**，实际运行版本为 **LLVM `22.1.8`**（满足 VS STL `Clang >= 22` 要求，同一目录内提供 `clang`、`clang++` 与 `llvm-readobj`）。
2. **外部安装程序 SHA256 安全评估（后续 CI 加固必改项）：**
   - **当前风险评估：** 当前 [`.github/workflows/ci.yml`](.github/workflows/ci.yml) 通过 `Invoke-WebRequest` 拉取外部 `LLVM-$ver-win64.exe` 后直接执行 `/S` 静默安装，**尚未对安装包执行 SHA-256 校验和比对**（存在供应链或镜像篡改执行未校验二进制的风险）。
   - **后续整改建议（留待 `P1-06` 或独立 CI 安全加固提交，本验收归档轮不改代码）：** 移除 `23.1.4` 404 无效尝试，明确固定已知可用包版本号（`22.1.8` 或经核验的 `.msi`/`.exe` URL）并硬编码其官方 `SHA-256`，在 `Start-Process` 执行前强制执行 `(Get-FileHash -Algorithm SHA256).Hash -eq $expectedSha256`，校验不匹配立即终止流水线；或优先结合官方 GPG/GitHub Attestation 验证。

---

## 4. 保留的未完成事项与原有风险（`TASK-04`，严禁标为已解决）

1. **macOS `APFS` 实卷与 `.dylib` 导出验证：** 继续保持 **`DEFERRED`**（未在当前 Phase 0 / `P1-01A` 范围实施）。
2. **Windows 第三方依赖获取策略：** `utf8proc` 与 `libarchive` 在 Windows 构建中的取得方式（`vcpkg` / `CMAKE_PREFIX_PATH` / 离线源码）按原计划留待 **`P1-02` / `P1-03`** 实际引入依赖前完成与验证（目前 `cmake/ArcxDependencies.cmake` 保持默认禁用与禁静默下载边界）。
3. **CI 外部 LLVM 安装包 SHA-256 校验缺口（`OPEN-CI-01`）：** 见上文第 3 节评估，待后续 CI 安全加固阶段落地。
4. **Phase 0 原有开放风险（完整保留，见 [`PHASE0_OPEN_ISSUES.md`](PHASE0_OPEN_ISSUES.md)）：**
   - `OPEN-01`（`PARTIAL`）：Linux 环境缺失 `en_US.UTF-8` locale；
   - `OPEN-02`（`PARTIAL` / `TO_VALIDATE`）：`libarchive 3.8.11` ZIP `mktime`/`localtime_r` 触发 `libc` TSan 竞态告警（`0.1` 严禁多 Context 并发 ZIP 头部操作，`0.2+` 解锁并发须过双 TSan 零告警门禁）；
   - `OPEN-03`（`DEFERRED`）：macOS `APFS` 与 `.dylib`；
   - `OPEN-04`（`NOT_TESTED` / `PLANNED`）：`ARCX` 项目命名合规检索及正式私密安全响应渠道尚未建立。

> **停止状态：** **`P1-01A`（Core Build Infrastructure）技术验收归档已全部完成**。本轮仅更新文档与校验清单，未进入 `P1-02`，停止等待外部复审批准。
