# ARCX Phase 1 开工前最终技术自检报告（`PRE-P1-01`）

- **当前唯一基线：** `phase0-v1.0.5`
- **基准 Git HEAD：** `8580f4628a94c458182b763ddb22232aca56db51`（`docs(phase0): archive v1.0.5 Windows 11 NTFS rerun logs`）
- **自检范围与禁止声明：** 本次检查基于当前仓库真实源码与配置快照；顶层正式目录 `cmake/`、`src/`、`include/` **当前均不存在**（纯 Phase 0 验证与设计基线）。本轮**未编写正式 `0.1` 产品代码、未修改/冻结公共 C API、未实现压缩/解压/读取/写入业务**，完成后即停止等待外部审查批准 `P1-01A`。

---

## 1. 当前基线与工程现状核查（`TASK-01`）

1. **Git 基线验证：**
   - 分支：`phase0-v1.0.5`，基准 `HEAD`：`8580f4628a94c458182b763ddb22232aca56db51`。
   - 顶层 `cmake/`、`src/`、`include/`：**`NOT_PRESENT`**（不存在任何历史残留或混杂草稿代码）。
   - 现有全部可编译源码与脚本严格位于 [`tests/phase0/`](tests/phase0/)（`p0_01_environment` .. `p0_12_quality_pipeline` 及 `run_windows_checks.ps1`）。
2. **明确结论：** 严禁将 `tests/phase0/` 测试工程整体拷贝为正式库；仅允许按职责抽取纯算法、导出演示模板与经过审计的安全原语逻辑，其余全部保留在历史验证目录。

---

## 2. 现有可复用源码评估与差异清单

### 2.1 Phase 0 源码分类处置清单

| 来源文件 / 原型模块 | 处置分类 | 复用范围与移植说明 |
|---|---|---|
| [`p0_11_abi_prototype/include/arcx_proto/export.h`](tests/phase0/p0_11_abi_prototype/include/arcx_proto/export.h) | **可参考模板（改名复用）** | `ARCX_PROTO_STATIC` / `ARCX_PROTO_BUILDING_DLL` / `__declspec` / `__attribute__((visibility("default")))` / `__cdecl` 逻辑完整，重命名为正式 `include/arcx/export.h`（`ARCX_STATIC`、`ARCX_BUILDING_DLL`、`ARCX_API`、`ARCX_CALL`） |
| [`p0_11_abi_prototype/src/libarcx_proto.map`](tests/phase0/p0_11_abi_prototype/src/libarcx_proto.map) | **可参考模板（改名复用）** | Linux ELF 严格白名单导出 + `local: *;` 结构，改写为 `src/libarcx/libarcx.map` |
| [`p0_10_path_normalization/src/main.c`](tests/phase0/p0_10_path_normalization/src/main.c) (`L73–251`, `L281–399`) | **须重构移植** | `validate_utf8_strict()`、`build_safe_display_utf8()`、`is_win_reserved_stem()`、`has_win_illegal_char()`、`compute_comp_key()` 及分层解析模型须剥离测试框架，修复遗漏的 `malloc` 空指针检查、枚举及策略分歧后移植至 `src/libarcx/path/` |
| [`p0_06_cancellation/src/main.c`](tests/phase0/p0_06_cancellation/src/main.c) (`L22–26`, `L51–90`) | **须重构移植** | 单调时钟 `clock_gettime(CLOCK_MONOTONIC)` 与原子取消 `release/acquire` 语义须剥离裸 `<pthread.h>` 与 `<stdatomic.h>`，收敛为 `src/libarcx/platform/` 原语 + `src/libarcx/core/cancel.c` |
| [`p0_07_locale/src/main.c`](tests/phase0/p0_07_locale/src/main.c) (`L1–90`) & [`p0_09_windows_safety/src/main.c`](tests/phase0/p0_09_windows_safety/src/main.c) (`L84–198`) | **部分原语移植（仅无副作用检查）** | 仅移植只读 `nl_langinfo(CODESET)` 探测（`platform_posix.c`）及 Win32 `MultiByteToWideChar(MB_ERR_INVALID_CHARS)` UTF-8↔UTF-16 转换与保留名辅助（`platform_win32.c`）；**`0.1` 不移植磁盘写入及 `FSCTL_SET_REPARSE_POINT` 对抗构造代码** |
| [`p0_04_external_fallback/src/main.c`](tests/phase0/p0_04_external_fallback/src/main.c)、`p0_02`/`p0_03`/`p0_05` | **逻辑移植到 `P1-03` 探针** | 仅移植 `archive_*_version() != NULL` + 严格 `== ARCHIVE_OK` 双锁守卫及纯内存 L4 微型探测序列到 `src/libarcx/backend/libarchive_probe.c`（禁用 `format_all`/`filter_all`/`*_program`/`write_disk`） |
| [`p0_12_quality_pipeline/.clang-tidy`](tests/phase0/p0_12_quality_pipeline/.clang-tidy) & [`run.sh`](tests/phase0/p0_12_quality_pipeline/run.sh) | **规则/门禁逻辑移植，脚本独立** | `.clang-tidy` 规则与“工具退出码 + 非 Annex-K 分类双重门禁”设计可提取至 `0.1` CI；`p0_12` 自身整体作为 Phase 0 历史全集复现工具保留 |
| `p0_01`–`p0_12` 全测试 `main()`、`canary_bin/`、`fake_clang_tidy.sh`、`p0_11_abi_prototype/src/arcx_proto_cpp_impl.cpp` | **仅保留在测试目录** | 属于验证桩、模拟攻击器与故障注入夹具，**禁止进入正式 `src/libarcx/`** |

### 2.2 已检出的重复实现（须在 `0.1` 收敛去重）

1. **UTF-8 严检重复：** 存在于 `p0_10_path_normalization/src/main.c` (`validate_utf8_strict`)、`p0_07_locale/src/main.c`，另与 `p0_09_windows_safety/src/main.c` (`MultiByteToWideChar`) 并存 -> 正式库收敛为 `src/libarcx/path/` 唯一 RFC-3629 UTF-8 校验入口。
2. **Windows 保留名/非法字符校验重复：** `p0_10` 字节层 `is_win_reserved_stem`/`has_win_illegal_char` (`L137–174`) 与 `p0_09` 宽字符层 `is_win_reserved_w` (`L110–198`) 逻辑重复 -> `0.1` 统一由 `src/libarcx/path/` 组件校验器负责。
3. **导出宏与布局探针命名两套并存：** `ARCX_PROTO_*`（`p0_11`）与设计文档 `ARCX_*`（`BUILD_AND_ABI_EXPORTS.md`）-> `P1-01A` 直接启用正式内部/公开宏名空间 `ARCX_*`，不沿用 `ARCX_PROTO_*`。

### 2.3 已检出的源码与设计文档不一致点

1. **`p0_10` vs `UNICODE_AND_PATHS.md` 枚举/策略不一致：**
   - `p0_10/src/main.c` L39–43 `arcx_path_enc_t` 为 `{ENC_ASCII=0, ENC_UTF8=1, ENC_RAW_NON_UTF8=2}`；`UNICODE_AND_PATHS.md` L22 为 `{ARCX_PATH_ENC_UNKNOWN=0, ARCX_PATH_ENC_UTF8=1, ARCX_PATH_ENC_RAW_POSIX=2, ARCX_PATH_ENC_UTF16_ORIG=3}`。
   - `p0_10/src/main.c` L287/L290 在 `ARCX_FS_POSIX_STRICT_BYTES` 下亦无条件拒绝 `C:` 与 `\`，而文档 §3.1/§3.2 区分模式；另 `p0_10` L303 (`build_safe_display_utf8`) 与 L383 (`malloc(clen + 1u)`) 缺少 `NULL` 判断。
2. **`p0_11/CMakeLists.txt` 硬编码 GCC/Linux 选项：** `L27–30` 与 `L53–56` 直接使用 `-Wl,--version-script=...`、`-Wl,--exclude-libs,ALL` 及 `-Wall ... -Werror`，无 `CMAKE_SYSTEM_NAME` / `MSVC` 判断，无法直接跨 Windows MSVC / macOS 运行（Windows `run_windows_checks.ps1` 此前绕过了 CMake 直接调 `clang`/`cl`）。
3. **`p0_11` 错误返回 vs `ERROR_MODEL.md` / `API_DESIGN.md`：** 原型合并了 `arcx_proto_status_t`，正式 `0.1` 须严守 `arcx_result_status`（4 种终局状态）与 `arcx_error` / `arcx_error_category` 分离。
4. **`p0_06` 直接暴露 `<stdatomic.h>` + `<pthread.h>`：** 未经 `platform/` 隔离 MSVC/Windows 原语。

---

## 3. 正式 `0.1` 模块依赖关系（`CORE_SKELETON_DESIGN.md` 对齐）

```text
arcx::cli (src/cli/: 仅 include/arcx/ 公开草案头；P1-04 doctor/backends/formats)
   │
   ▼  (strictly unfrozen C11 ABI)
arcx::libarcx_shared / arcx::libarcx_static (src/libarcx/)
   ├── core/        (P1-01 version, P1-02 context/cancel/error, P1-04 diag, P1-05 json_writer)
   ├── capability/  (P1-03 静态能力模型 & L1–L4 框架)
   ├── backend/     (P1-03 Backend Manager + 仅只读探针 libarchive_probe.c; 0.1 无业务读写)
   ├── path/        (P1-02 arcx_path_view + 4 策略 collision_key; utf8proc)
   └── platform/    (P1-02 唯一 OS/编译器差异隔离点: 原子取消/互斥/单调时钟/CODESET/UTF-16)
```

- **单向无环铁律：** `cli/` 禁止包含 `src/libarcx/*` 或 `<archive.h>`/`<windows.h>`；`<windows.h>`/`<pthread.h>`/`<langinfo.h>` 禁止穿透 `platform/`；`0.1` 严格不含 `reader.c` / `writer.c` / `staging` 提取或压缩业务代码。

---

## 4. `P1-01A` 构建系统实施前检查与技术风险（`TASK-02`）

| 检查项 | 当前状态分类 | 技术核查结论与实施要求 |
|---|---|---|
| **GCC C11 参数** | **已验证** | `-std=c11 -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror`（`gcc 16.2.1` 下 `P0-01`–`P0-12` 实证通过） |
| **Clang C11 参数** | **已验证** | Linux `clang 23.1.5` 与 Windows `clang 23.1.4` 均已验证 `-std=c11 -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror` |
| **MSVC C11 参数** | **已验证（单命令） / 需在 CMake 重验证** | `cl 19.52.37029` 已用 `/std:c11 /W4 /WX` 通过 `P0-09` 单文件构建，但尚未跑通多文件 + `Ninja` + `MSVC` 正式 `CMakeLists.txt` |
| **`CMAKE_C_EXTENSIONS OFF`** | **已验证** | 在 `P0-11`/`P0-12` 中均设为 `ON/OFF`（要求 `C_STANDARD_REQUIRED ON`、`C_EXTENSIONS OFF`）；注意后续 `platform_posix.c` 若需 POSIX 扩展（如 `clock_gettime`/`nl_langinfo`）须显式在 `.c` 顶部或 `PRIVATE` 定义 `_POSIX_C_SOURCE=200809L`，不得污染公共头文件 |
| **Ninja 构建** | **已验证（Linux） / 需重验证（Win+CMake）** | Linux `ninja 1.13.2` 全线跑通；Windows 环境变量已有 VS 自带 `ninja.exe`（`win_env_and_summary.log` 已发现），需在 `P1-01A` 实测 `cmake -G Ninja` |
| **静态库与动态库目标关系** | **仍有架构/CMake 风险（重点）** | 见下节 **`arcx::libarcx` 目标语义专项分析** |
| **Windows DLL 导出宏** | **已验证（Clang）/ 需补测 MSVC DLL CMake** | `p0_11` 已验证 `clang -shared` + `__declspec(dllexport/dllimport)` + `--out-implib` / `/IMPLIB:`（`llvm-readobj --coff-exports` 严格 9 符号）；正式 CMake `CMAKE_WINDOWS_EXPORT_ALL_SYMBOLS` 须保持 `OFF`，禁止生成通配 `.def` |
| **Linux ELF 版本脚本** | **已验证（Linux） / 需加 OS 守卫** | `-Wl,--version-script=libarcx.map` 与 `-Wl,--exclude-libs,ALL` 有效，但必须用 `if(CMAKE_SYSTEM_NAME STREQUAL "Linux")`（且区分 GNU ld / lld，macOS `AppleClang` `ld64` 不支持该参数）隔离 |
| **CMake 安装与消费端配置** | **需重新验证（Phase 0 未测 `install`）** | `P0-11` 仅在同构建树内链接消费端；`P1-01A` 须全新实现并实测 `cmake --install` + 独立进程 `find_package(arcx CONFIG REQUIRED)` + `pkg-config --cflags --libs arcx`（含静态 `Libs.private`） |
| **`SYSTEM` / `PORTABLE` 依赖模式** | **仍有跨平台落差风险** | Linux 下 `SYSTEM` 模式 `pkg-config` 齐全（`libarchive 3.8.11`, `libutf8proc 2.12.0`, `zlib 1.4`）；**Windows 缺少统一 `pkg-config` 假设**，`PORTABLE`（静态依赖打包）与 Windows 第三方库发现机制尚未在 CMake 实测 |

### 重点核查：`arcx::libarcx` 的静态/动态目标语义陷阱

依据 [`BUILD_AND_ABI_EXPORTS.md`](docs/01-architecture/BUILD_AND_ABI_EXPORTS.md) 第 3 节，工程拟同时支持 `arcx::libarcx_shared`、`arcx::libarcx_static` 与默认别名 `arcx::libarcx`。实施前明确以下 CMake 硬坑与规定做法：
1. **构建树内 vs 安装包导出冲突：** CMake **`install(EXPORT arcxTargets ...)` 禁止导出 `ALIAS` 目标**。因此：
   - 仅在构建树（`SUBPROJECT` / `add_subdirectory`）时定义 `add_library(arcx::libarcx ALIAS <shared_or_static>)`；
   - 在生成的 `arcxConfig.cmake` 中，由模块判断 `TARGET arcx::libarcx_shared` / `TARGET arcx::libarcx_static`（及用户可选 `ARCX_USE_STATIC_LIBS`），在包导入期动态创建 `add_library(arcx::libarcx INTERFACE IMPORTED)` 并将 `INTERFACE_LINK_LIBRARIES` 指向对应目标。
2. **宏传播污染防范：**
   - `arcx_shared` 必须以 **`PRIVATE`** 设置 `ARCX_BUILDING_DLL`（严禁 `PUBLIC`，否则消费端编译误用 `dllexport`）；
   - `arcx_static` 必须以 **`PUBLIC`** 设置 `ARCX_STATIC`（无论直接链接 `arcx::libarcx_static` 还是通过 `arcx::libarcx` 间接链接，Windows 消费端均自动关闭 `__declspec(dllimport)`，防止 `LNK2019 __imp_arcx_*` 链接失败）；
   - **`0.1` 不使用共享 `OBJECT` 库直接同时打包静态与动态目标的混淆做法**：在 Windows / MSVC 下，动态对象编译带 `-DARCX_BUILDING_DLL`，静态对象无该宏（或需 `-fPIC` 差异），两目标应各自显式拥有一致源码列表而非强行混编同组 `.o`/`.obj`。

---

## 5. `P1-02` 高风险设计预检（`TASK-03`）

### 5.1 `Path`（`arcx_path`）移植评估

- **完整迁移可行性：** 可以完整移植 `P0-10` 全部 `20×4` 碰撞与归一化用例。
- **`raw_bytes` 不可变保证：**
  - `arcx_path` 内部持有一份只读原始字节副本（`const uint8_t *raw_bytes; size_t raw_len;`）及组件切片引用；所有 `utf8proc`（`tolower` / `DECOMPOSE | CASEFOLD`）运算严格输出到独立的内存缓冲 `collision_key`，**严禁**回写或覆写 `raw_bytes` 或 `raw_comps`。
  - 须补全 `p0_10` 原型中遗漏的 `malloc` 返回 `NULL` 防御，并对齐 `UNICODE_AND_PATHS.md` 的四态 `arcx_path_encoding` 与四策略 `arcx_fs_policy`。
- **开工前需明确策略口径：** `ARCX_FS_POSIX_STRICT_BYTES` 模式下对条目中反斜杠 `\` 与 `C:` 前缀是维持全策略统一拒绝（当前 `p0_10` 行为）还是仅按平台策略拒绝（建议归档条目统一拒 `\` 和驱动器前缀以保安全，开工前确认即定案）。

### 5.2 `Context` 与跨线程取消契约（严格防误用）

- **Context 所有权规则：** 调用方通过 `arcx_context_create()` 获取独占不透明指针 `arcx_context *`，由同一所有方负责调用 `arcx_context_destroy()` 释放；`ctx` 不接管调用方传入的 `user_data` 内存，回调借用指针仅在单次同步 API 调用返回前有效。
- **跨线程取消内存序：**
  - 触发端 `arcx_context_request_cancel(arcx_context *ctx)` 对内部原子标志执行 **`atomic_store` (`memory_order_release`)**（或等价全屏障原语 `InterlockedExchange`）；
  - 执行端工作循环与安全检查点以 **`memory_order_acquire`** 读取；仅保证单调状态变迁（`0 -> 1`），不依赖复杂互斥锁（信号/工作线程安全且无锁死）。
- **Context 销毁期间生命周期限制（严禁误解）：**
  - **禁止把原子取消标志的线程安全误认为 Context 生命周期线程安全！**
  - 内部取消状态随 `arcx_context *` 堆内存分配和释放。**`Cancel` 与 `Destroy` 契约：** 调用方必须在工作线程退出且所有外部取消触发线程通过 `join()` / 明确同步屏障确认**不再访问 `ctx` 指针之后**，才允许调用 `arcx_context_destroy(ctx)`；在 `destroy(ctx)` 开始执行后向同一指针调用 `request_cancel(ctx)` 属于调用方 Use-After-Free 违约行为（库内不借引用计数掩盖，文档须显式警告）。
- **回调重入限制：** 当 `ctx` 处于任何回调函数（progress / log / passphrase）执行栈帧内部时，**严禁**重入调用同一 `ctx` 的任何配置、计划或销毁接口；唯一允许是触发只读取消标志。
- **并发 ZIP 红线重申：** `0.1` 明确不支持多 `arcx_context` 并发 ZIP 头部操作，严禁通过 `tzset()` 或 TSan suppression 掩盖 `OPEN-02`。

### 5.3 MSVC C11 原子与跨平台原语隔离方案

- **问题根源：** MSVC `/std:c11`（含 `MSVC 14.52` 与针对 `x86_64-pc-windows-msvc` 的 `clang`）长期缺失 POSIX `<pthread.h>`，C11 `<threads.h>` 存在 `__STDC_NO_THREADS__` 差异，且 `<stdatomic.h>` 在 MSVC 与 Clang-cl/LLVM 间对部分编译器标志与结构体内嵌布局支持存在版本约束。
- **隔离方案（`platform/` 唯一边界）：**
  1. 公共头 `include/arcx/*.h` 与业务 C 结构头中**严禁包含 `<stdatomic.h>`、`<threads.h>`、`<pthread.h>` 或 `<windows.h>`**，对外结构仅使用 `<stdint.h>` 定宽字段或完全 Opaque 指针。
  2. `src/libarcx/platform/platform.h` 声明内部不透明/定长原语：`arcx_atomic_flag`（封装 `int32_t` 或 `struct { volatile long v; }` / `_Atomic int32_t`）、`arcx_mutex`、`arcx_mono_now_ns(void)`：
     - **POSIX (`!_WIN32`, GCC/Clang C11)：** 使用 `<stdatomic.h>`（若 `!defined(__STDC_NO_ATOMICS__)`，否则 GCC/Clang `__atomic_load_n`/`__atomic_store_n`）+ `<pthread.h>` `pthread_mutex_t` + `clock_gettime(CLOCK_MONOTONIC)`；
     - **Windows (`_WIN32`, MSVC `cl` 与 `clang-msvc`)：** 统一采用 `<windows.h>` `LONG` + `InterlockedExchange` / `InterlockedCompareExchange` + `SRWLOCK` + `QueryPerformanceCounter`（不依赖 `<stdatomic.h>` 在 MSVC `/std:c11` 下的可选开关 `/experimental:c11atomics`，保证双编译器行为一致）。

---

## 6. 跨平台工具链预检（`TASK-02` & `TASK-04`）

| 平台 | 工具链与核心库 | 实测检查结果 | 待补验证环节 |
|---|---|---|---|
| **Linux (`x86_64`)** | `gcc 16.2.1`、`clang 23.1.5`、`clang-tidy 23.1.5`、`cmake 4.5.1`、`ninja 1.13.2`、`libarchive 3.8.11`、`libutf8proc 2.12.0`、`zlib 1.4` | **全数在位并已在本机实测可用** | `P1-01` 完成后测试顶层新工程 `install` + `find_package` + `pkg-config` |
| **Windows 11 (`x64`)** | `clang 23.1.4` (`x86_64-pc-windows-msvc`)、`MSVC cl 19.52.37025`、`lld-link`、`cmake`、`ninja`、`llvm-readobj` | **已通过 `C:\ARCX-Windows-Test-v1.0.5` 验证双编译器就绪** | **尚未通过 `CMake + Ninja` 运行顶层项目构建**；`utf8proc` 与 `libarchive` 在 Windows 构建期定位策略待定 |
| **macOS** | — | **`DEFERRED`（`OPEN-03`）** | 延期至独立 macOS 实机验证阶段 |

### 质量体系与 CI 边界拆分（`TASK-04`）

- **Phase 0 历史复现工具（保留于 `tests/phase0/`，不混入 `0.1` 发布 CI）：**
  - `tests/phase0/p0_01`..`p0_11`（含 `p0_07` TSan ZIP 竞态重现、`prepare_libarchive.sh` 源码拉取编译）与 `tests/phase0/p0_12_quality_pipeline/`（专用于验证 Phase 0 16 个可行性原型，对 `P0-07` 返回 `exit 20` `PARTIAL_KNOWN_TSAN_RISK`）。
- **正式 `0.1 Core Skeleton` CI 体系（可复用 `p0_12` 的技术设计模式，独立搭建于顶层 `tests/` 与 `.github/workflows/`）：**
  - **Linux ASan/UBSan 复用评估：** 可直接复用 `p0_12_quality_pipeline/CMakeLists.txt` 的 sanitizer flag 思路（`-fsanitize=address,undefined -fno-omit-frame-pointer -g -O1` + `ASAN_OPTIONS=detect_leaks=1:abort_on_error=0` + `UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1`）和 `run.sh` 的 `clang-tidy` 双门禁/故障注入模式到顶层正式 CMake/CI，但目标改为编译测试 `src/libarcx` 与正式 `tests/unit/`、`tests/abi/`。
  - **正式 `0.1` CI 必须全绿（`exit 0`，禁止 `20` 或 suppression）：**
    1. Linux `GCC` `-Werror` + `Clang` `-Werror` + `Ninja` + `cmake --install` + 独立消费者 smoke test + `nm -D` 导出表审计；
    2. Linux `ASan + UBSan` + `clang-tidy` 双门禁（工具 `== 0` 且非 Annex-K 警告 `== 0`）；
    3. Linux `TSan` **仅测 `arcx_context_request_cancel` 等 `0.1` 已承诺边界**（`0` 警告 `exit=0`，**严禁**加入 suppression 文件，也**不在 `0.1` CI 跑未解锁的多 Context ZIP 压测**）；
    4. Windows `Clang` + `MSVC cl` 通过 `CMake + Ninja` 编译共享/静态库、`llvm-readobj --coff-exports` 校验、C11/C++17 消费者运行与静态禁令扫库（零 `archive_write_disk`/`format_all`/`*_program`）。

---

## 7. 建议的 `0.1 Core Skeleton` 正式源码目录树（`TASK-05` §7）

*(以下仅限 `P1-01`–`P1-06` 范围内，严格不包含 `reader.c`/`writer.c`/`staging`/`compress`/`extract` 业务文件)*

```text
CMakeLists.txt
cmake/
  ArcxCompilerWarnings.cmake
  ArcxSanitizers.cmake
  ArcxDependencies.cmake
  arcxConfig.cmake.in
  arcx.pc.in
include/
  arcx/
    export.h
    version.h
    arcx.h
    types.h
    error.h
    context.h
    capability.h
    diag.h                  # 0.1 仅暴露 doctor/backends/formats 只读诊断草案，未冻结
src/
  libarcx/
    libarcx.map
    core/
      version.c
      context.c
      cancel.c
      error.c
      diag.c
      json_writer.h
      json_writer.c
    path/
      arcx_path.c
      collision_key.c
    capability/
      capability.c
      capability_internal.h
    backend/
      backend_manager.c
      backend_iface.h
      libarchive_probe.c    # 仅 L1–L4 只读探测与双锁校验，无业务读写
    platform/
      platform.h
      platform_posix.c
      platform_win32.c
  cli/
    main.c
    cmd_diag.c              # 仅 --version / doctor / backends / formats
tests/
  unit/
  abi/
  cli/
  phase0/                   # 完整保留历史验证基线（不直接当正式库）
examples/
  c11_doctor_example.c
  cpp17_capabilities_example.cpp
```

---

## 8. 开工前必须解决的问题（Pre-`P1-01` 确认门禁）

1. **外部独立审查放行：** 正式批准基于 `v1.0.5` (`8580f46`) 启动 Phase 1 (`P1-01A`)。
2. **Windows 构建期依赖策略确认（阻塞 `P1-01`/`P1-02` 联调）：** 明确 Windows `0.1` 构建中 `utf8proc` 与 `libarchive` 的获取方式（如 `vcpkg` manifest、`CMAKE_PREFIX_PATH` 预装包，或 `PORTABLE` 模式下随库编译受审源码子目录），因为 Windows 默认环境无 `pkg-config`。
3. **`arcx_path` 在 `POSIX_STRICT_BYTES` 下的 `\` 与 `C:` 口径终审（影响 `P1-02`）：** 确认是沿用 `p0_10` 全部策略统一拒收 `\`/`C:`（更安全的归档入口基准），还是允许纯粹 POSIX 策略保留组件内 `\` 字节。
4. **范围红线重申：** 确认 `P1-01A` 仅落地构建系统、静态/动态目标、导出宏/版本脚本、版本占位与内部最小空桩构建测试，**不夹带正式公共 C API 冻结与业务能力代码**。

---

## 9. `P1-01A` 完成后的验收清单

- [ ] 顶层 `CMakeLists.txt` + `cmake/` 可使用 `Ninja` 在 Linux（`GCC` `-std=c11 -Werror`、`Clang` `-std=c11 -Werror`）与 Windows（`Clang` + `MSVC cl /std:c11 /W4 /WX`）全量零警告配置并编译通过；
- [ ] `CMAKE_C_EXTENSIONS OFF` 全局生效；
- [ ] `arcx::libarcx_shared`、`arcx::libarcx_static` 与安装期合成的 `arcx::libarcx` 均可在静态/动态双模式下正常链接消费端（Windows 无 `__imp_` 冲突）；
- [ ] Linux `nm -D --defined-only` 验证 `.so` 严格仅导出版本节点下规范符号，Windows `llvm-readobj --coff-exports` 验证 `.dll` 导出表严格受控；
- [ ] `cmake --install` 产物配合独立构建树测试 `find_package(arcx CONFIG REQUIRED)` 与 `pkg-config` 消费成功；
- [ ] 静态检查脚本确认零 `archive_write_disk` / `archive_read_disk` / `archive_read_support_format_all` / `*_program` 及公开头泄露句柄；
- [ ] 此时仍无压缩/解压/归档读写业务逻辑，公共 C API 标记为 `UNFROZEN / 0.1.0-dev`。

> **停止状态声明：** `PRE-P1-01` 最终技术自检已完成，未编写任何 `0.1` 业务/API 实现，等待外部审查结果与 `P1-01A` 正式开工批准。
