# ARCX `P1-02A`（Core Context / Error Model / Cancellation）阶段完成报告

- **当前状态：** **`Linux 全量实测 PASS（GCC / Clang / Toggle / ASan+UBSan / 零 suppression TSan）；Windows MSVC & Clang / GitHub Actions CI 为 NOT_TESTED（已导出独立 Windows 测试包待测）`**
- **开发分支：** `phase1-p1-02a-context-error-cancel`
- **P1-01A 基线分支 / Commit：** `phase1-p1-01a-build-system` (`858f6921739b1c8e1c7b6a6b48b63ea871683706`)
- **公共 C API 状态：** **`UNFROZEN`（`ARCX_API_FROZEN == 0`，`ARCX_API_DRAFT_VERSION == 1u`，`0.1.0-dev`）**
- **严格边界声明：**
  - 本批次**仅**实现 Core Context、Error Model、Cancellation、基础 Platform 原语、30 符号精确白名单审计及配套测试与文档；
  - **未**实现 `arcx_path` / `collision_key`（留待 `P1-02B`）；
  - **未**引入或调用 `utf8proc` / `libarchive` / `zlib` / `zstd`；
  - **未**实现 `Backend Manager`、四层探测、`JSON Writer`、`doctor` / `backends` / `formats` CLI、归档读写压缩解压及多 Context 并发 ZIP。
  - 所有 `P1-01A` 原始报告与验证日志（`tests/phase1/p1_01a_reports/`）保持原样未改动。

---

## 1. 本批次交付文件与核心实现说明

| 文件路径 | 职责与实现要点 |
|---|---|
| [`include/arcx/arcx.h`](include/arcx/arcx.h)、[`include/arcx/types.h`](include/arcx/types.h)、[`include/arcx/error.h`](include/arcx/error.h)、[`include/arcx/context.h`](include/arcx/context.h) | 未冻结公共 C11/C++17 头文件草案（`extern "C"`、`ARCX_API`/`ARCX_CALL`、Opaque `arcx_context` / `arcx_error`、输入结构首置 `uint32_t struct_size` + `uint32_t version`、`*out_err = NULL` 入口归零约定、0 底层 OS/libarchive 句柄暴露） |
| [`src/libarcx/platform/platform.h`](src/libarcx/platform/platform.h)、[`src/libarcx/platform/platform_posix.c`](src/libarcx/platform/platform_posix.c)、[`src/libarcx/platform/platform_win32.c`](src/libarcx/platform/platform_win32.c) | 内部平台原语（不导出、不假定 `<threads.h>` 存在）：POSIX 使用 C11 `<stdatomic.h>` / `__atomic` + `pthread_mutex_t` + `clock_gettime(CLOCK_MONOTONIC)` + `errno`；Win32 使用 `InterlockedExchange` / `InterlockedCompareExchange` + `SRWLOCK` + 溢出安全的 `QueryPerformanceCounter` + `GetLastError()` |
| [`src/libarcx/core/error_internal.h`](src/libarcx/core/error_internal.h)、[`src/libarcx/core/error.c`](src/libarcx/core/error.c) | 正交 `arcx_result_status` / `arcx_error_category` / `arcx_os_error_domain` 与结构化 `arcx_error`（入口置 `*out_err = NULL`、深拷贝字符串、`arcx_error_attach_cause()` 限深 `<= 4` 层并防环、迭代 `arcx_error_free()` 避免深链递归） |
| [`src/libarcx/core/context.c`](src/libarcx/core/context.c) | `arcx_global_init()`（可重试平台初始化，不注册 Backend/libarchive）、`arcx_resource_limits_init()`、`arcx_context_options_init()`、`arcx_context_create()` / `arcx_context_destroy()`（参数/零头部/范围严格校验，防御性非零限额默认值，`max_threads <= 1`）、原子 `release`/`acquire` 取消请求与溢出安全的 `max_elapsed_ms` 检查点 `arcx_context_check_checkpoint()` |
| [`src/libarcx/libarcx.map`](src/libarcx/libarcx.map)、[`scripts/verify_pe_exports.ps1`](scripts/verify_pe_exports.ps1) | 从 P1-01A 的 4 符号白名单扩展为精确 **30 符号**白名单（严禁 `arcx_*` 通配；`test_export_visibility_shared` 夹具继续验证零 `arcx_internal_build_marker` / `arcx_plat_*` 泄漏） |
| [`CMakeLists.txt`](CMakeLists.txt)、[`cmake/arcxConfig.cmake.in`](cmake/arcxConfig.cmake.in) | 接入 `core/error.c`、`core/context.c` 与平台源文件；非 Win32 私有链接 `Threads::Threads` 并在 `arcxConfig.cmake` 与静态 `arcx.pc`（`Libs.private: -lpthread`）传递依赖；新增 `P1_02A_ErrorModel`、`P1_02A_ContextCancel`、`P1_02A_CrossThreadCancel` |
| [`tests/unit/test_error_model.c`](tests/unit/test_error_model.c)、[`tests/unit/test_context_cancel.c`](tests/unit/test_context_cancel.c)、[`tests/unit/test_tsan_cancel.c`](tests/unit/test_tsan_cancel.c)、[`tests/consumer_smoke/consumer_c11.c`](tests/consumer_smoke/consumer_c11.c)、[`tests/consumer_smoke/consumer_cpp17.cpp`](tests/consumer_smoke/consumer_cpp17.cpp) | 错误链与校验单测、上下文/超时/取消边界单测、POSIX/Win32 跨线程取消压测（`P1_02A_CrossThreadCancel`）及 C11/C++17 `arcx.h` 消费者端验证 |
| [`.github/workflows/ci.yml`](.github/workflows/ci.yml)、[`scripts/verify_p1_02a_linux.sh`](scripts/verify_p1_02a_linux.sh)、[`scripts/verify_p1_02a_windows.ps1`](scripts/verify_p1_02a_windows.ps1) | CI 升级 30 符号白名单 + Linux ASan/UBSan + 零 suppression TSan，以及本地 Linux / Windows 独立验收脚本 |
| 同步修订的 6 份设计文档 | [`PHASE1_IMPLEMENTATION_PLAN.md`](PHASE1_IMPLEMENTATION_PLAN.md)、[`docs/01-architecture/API_DESIGN.md`](docs/01-architecture/API_DESIGN.md)、[`docs/01-architecture/ERROR_MODEL.md`](docs/01-architecture/ERROR_MODEL.md)、[`docs/01-architecture/CORE_SKELETON_DESIGN.md`](docs/01-architecture/CORE_SKELETON_DESIGN.md)、[`docs/03-security/RESOURCE_AND_CONCURRENCY.md`](docs/03-security/RESOURCE_AND_CONCURRENCY.md)、[`docs/PROJECT_STATUS.md`](docs/PROJECT_STATUS.md) |

---

## 2. 四平台及并发安全验证矩阵（严格如实记录）

| 验证维度 | 工具链与条件 | 覆盖内容 | 原始日志 | 状态 |
|---|---|---|---|---:|
| **Linux GCC** | `gcc 16.2.1` + `cmake 4.5.1` + `ninja 1.13.2` (`-Werror`) | Release 动/静双库 + `6/6` CTest + `nm -D` 30/30 精确 ELF 白名单（`libarcx.so` & 夹具）+ `install` + C11/C++17 `find_package` + `pkg-config` | [`p1_02a_linux_gcc.log`](tests/phase1/p1_02a_reports/p1_02a_linux_gcc.log) | **`PASS`** |
| **Linux Clang** | `clang 23.1.5` + `cmake 4.5.1` + `ninja 1.13.2` (`-Werror`) | 同上全流程 + 30/30 精确 ELF 白名单 + 动/静及 `ARCX_USE_STATIC_LIBS=ON` 消费端 + `pkg-config` | [`p1_02a_linux_clang.log`](tests/phase1/p1_02a_reports/p1_02a_linux_clang.log) | **`PASS`** |
| **Linux 开关组合** | `gcc 16.2.1` (`SHARED`-only & `STATIC`-only) | 验证仅动态库 / 仅静态库模式、`find_dependency(Threads)` 与静态 `arcx.pc` `Libs.private: -lpthread` | [`p1_02a_linux_toggles.log`](tests/phase1/p1_02a_reports/p1_02a_linux_toggles.log) | **`PASS`** |
| **Linux ASan+UBSan** | `clang 23.1.5` (`-DARCX_SANITIZER=ASAN_UBSAN`, `detect_leaks=1:halt_on_error=1`) | `6/6` CTest 零内存泄漏、零未定义行为 | [`p1_02a_linux_asan_ubsan.log`](tests/phase1/p1_02a_reports/p1_02a_linux_asan_ubsan.log) | **`PASS`** |
| **Linux TSan (零 suppression)** | `clang 23.1.5` (`-DARCX_SANITIZER=TSAN`, `halt_on_error=1:second_deadlock_stack=1`, **0 suppression 文件**) | `6/6` CTest（含 `P1_02A_CrossThreadCancel` 主/子线程并发 `arcx_context_request_cancel()`） | [`p1_02a_linux_tsan.log`](tests/phase1/p1_02a_reports/p1_02a_linux_tsan.log) | **`PASS`** |
| **范围与依赖红线审计** | 公共头 & `src/` 静态扫描 | 零 OS 句柄/私有头暴露、零 `arcx_path`/`utf8proc`/`libarchive`/Backend/JSON、`ARCX_API_FROZEN == 0` | [`p1_02a_boundary_audit.log`](tests/phase1/p1_02a_reports/p1_02a_boundary_audit.log) | **`PASS`** |
| **Windows MSVC (`x64`)** | 独立 Windows 测试包 `ARCX-Windows-Test-P1-02A` (`scripts/verify_p1_02a_windows.ps1`) | 待 Windows 实机运行 `cl` 构建、`ctest`、`arcx_context_request_cancel()` 跨线程、30/30 PE 白名单与消费者校验并回传日志 | — | **`NOT_TESTED`** |
| **Windows Clang (`22+`)** | 同上独立 Windows 测试包 (`scripts/verify_p1_02a_windows.ps1`) | 待 Windows 实机运行 LLVM `clang`/`clang++` 并回传日志 | — | **`NOT_TESTED`** |
| **GitHub Actions CI (`P1-02A`)** | `.github/workflows/ci.yml` | 本轮本地未推送运行云端 CI，待提交推送或 Windows 实测后再行触发 | — | **`NOT_TESTED`** |
| **macOS `APFS` / `.dylib`** | — | 继续按 Phase 0 / `OPEN-03` 决议延期 | — | **`DEFERRED`** |

---

## 3. 保留的未决边界与后续前提

1. **Windows 与云端 CI 实测留待回传：** `P1-02A` 在 Windows（MSVC + Clang + Win32 `CreateThread` 跨线程取消 + 30/30 PE 导出白名单）上的实际运行结果当前为 **`NOT_TESTED`**；已另行打包导出 **`ARCX-Windows-Test-P1-02A`** 供用户直接在 Windows 环境运行 `run_p1_02a_windows.ps1` 后回传日志归档。
2. **Phase 0 开放风险原样保留：** `OPEN-01`（缺 `en_US.UTF-8` locale）、`OPEN-02`（`0.1` 禁用多 Context 并发 ZIP 头部；`tzset()` 预热不标为已解决）、`OPEN-03`（macOS `APFS`/`.dylib` `DEFERRED`）、`OPEN-04`（项目命名检索与安全响应通道），以及 `OPEN-CI-01`（CI 外部 LLVM 安装包 SHA-256 校验与 Windows 第三方依赖策略）全部原样保留，不得标为已解决。
3. **停步等待：** 在获得 Windows `P1-02A` 实测回传与外部复审确认前，**停止推进，不提前进入 `P1-02B`（`arcx_path` / `utf8proc`）或 `P1-03`**。
