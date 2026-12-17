# ARCX Phase 1（`0.1 Core Skeleton`）正式开工任务拆分计划（v1.0.5）

- **唯一开发基线：** `phase0-v1.0.5`（对应 [`PHASE0_CLOSURE_V1_0_5.md`](PHASE0_CLOSURE_V1_0_5.md) 与 [`PHASE0_OPEN_ISSUES.md`](PHASE0_OPEN_ISSUES.md)）
- **依据文档：** [`docs/01-architecture/CORE_SKELETON_DESIGN.md`](docs/01-architecture/CORE_SKELETON_DESIGN.md)、[`docs/ROADMAP.md`](docs/ROADMAP.md)、[`docs/01-architecture/API_DESIGN.md`](docs/01-architecture/API_DESIGN.md)、[`docs/02-engine/BACKEND_SYSTEM.md`](docs/02-engine/BACKEND_SYSTEM.md)、[`docs/01-architecture/BUILD_AND_ABI_EXPORTS.md`](docs/01-architecture/BUILD_AND_ABI_EXPORTS.md)、[`docs/06-interface/JSON_OUTPUT_SPEC.md`](docs/06-interface/JSON_OUTPUT_SPEC.md)
- **当前实施进展（2026-12-16）：** `P1-01A`（CMake + Ninja + 符号白名单导出 + 版本骨架）已完成验收（Run `47485478667`）。**`P1-02A` / `P1-02A-R1`（`arcx_context` / `arcx_error` / 跨线程取消 / 基础 `platform/` 原语）技术实现与云端 CI 已验收 `PASS`**（`5acca86`，Run [`47509815775`](https://github.com/xiaokanchengyang/arcx-/actions/runs/47509815775)）。**`P1-02B`（Path Engine + `utf8proc 2.12.0` + Transactional Collision Trie）已完成全部 R1/R2 修复与跨平台验收 `ACCEPTED / PASS`**（代码基线 `f87a0c4`，GitHub Actions Run [`48932776888`](https://github.com/xiaokanchengyang/arcx/actions/runs/48932776888) 与最终 Run [`48933248657`](https://github.com/xiaokanchengyang/arcx/actions/runs/48933248657) 四平台全绿，详见 [`P1_02B_COMPLETION_REPORT.md`](P1_02B_COMPLETION_REPORT.md)）。**`P1-03-00`–`R2-C1` 设计终审修订已推送（`df91476`，Run [`48944499124`](https://github.com/xiaokanchengyang/arcx/actions/runs/48944499124) 仅验证既有 `P1-02B` 流水线）；`P1-03-01`（`libarchive 3.8.11` 与传递静态依赖离线集成、CMake Imported Targets、SBOM/许可证及依赖 smoke test）经历 `f9fc3cc`、`R1` `bdf9f62` 与 `R2` `1f6dd14` 修复后于 `R3` `6335db885342f61d570752d106c549170ed0eaf0`（Run [`49280825916`](https://github.com/xiaokanchengyang/arcx/actions/runs/49280825916)）达成 **`8/8 ACCEPTED / PASS`**，并经 `R4`–`R4-C3-F2`（代码验证基线 `433459f` · Run [`49726913464`](https://github.com/xiaokanchengyang/arcx/actions/runs/49726913464) `8/8 PASS`；上一文档快照 `ca5c264` · Run [`49760050682`](https://github.com/xiaokanchengyang/arcx/actions/runs/49760050682) `8/8 PASS`）完成工具链统一（全平台 `LLVM 23.1.7` + SHA-256）、下载可靠性与消费者验证收口，**`OPEN-CI-01` 正式关闭（`CLOSED / RESOLVED`）**，详见 [`P1_03_01_DEPENDENCY_REPORT.md`](P1_03_01_DEPENDENCY_REPORT.md) 与 [`P1-03-01-R4-CLOSE.md`](P1-03-01-R4-CLOSE.md)。`P1-03-02`（审查建议 `APPROVED WITH CONDITIONS`，`COND-01`–`COND-04` 已收敛为 `RESOLVED`，**当前 `P1-03-02 DESIGN CONDITIONS RESOLVED / READY FOR FORMAL EXTERNAL APPROVAL`，正式批准状态仍为 `PENDING_APPROVAL`**，见 [`P1-03-02-EXTERNAL-REVIEW.md`](P1-03-02-EXTERNAL-REVIEW.md) 与 [`P1_03_02_API_APPROVAL.md`](P1_03_02_API_APPROVAL.md)）待外部批复后开工，`P1-03-03`–`P1-03-04` 与 `P1-04`–`P1-06` 仍为 `PLANNED`，**公共 C API 继续保持 `ARCX_API_FROZEN == 0`（未冻结），精确 30 个导出符号保持不变，零 `Backend Manager` C 业务源码**。

---

## 全局并发与安全强制约束（Phase 1 不可违背红线）

所有 `P1-01`–`P1-06` 任务设计、编码与代码评审必须同时满足以下 11 条刚性约束：
1. **C11 核心：** `CMAKE_C_STANDARD 11`、`CMAKE_C_STANDARD_REQUIRED ON`、`CMAKE_C_EXTENSIONS OFF`（GCC/Clang `-Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror`，MSVC `/std:c11 /W4 /WX`）。
2. **`0.1` 单 Context 单线程使用：** 每个 `arcx_context *` 实例严格限于单线程顺序调用，回调中亦严禁重入同一 `context`。
3. **唯一跨线程安全接口：** **仅**取消请求函数 `arcx_context_request_cancel(arcx_context *ctx)` 允许从其他线程并发调用（通过 C11 原子操作 / `platform/` 原子原语实现 `memory_order_release` / `acquire` 语义）。
4. **明确禁止多 Context 并发 ZIP 头部操作：** 鉴于 `OPEN-02`（`P0-07` `libarchive 3.8.11` ZIP `mktime`/`localtime_r` 触发 `libc` TSan 竞态），`0.1` 不支持也不得承诺多 Context 并发 ZIP 头部读写；宿主进程严禁在库生命周期内并发修改 `TZ` 或 `LC_CTYPE`。
5. **严禁使用 TSan suppression 隐藏竞态：** 任何 CI、测试包装脚本或构建配置不得引入 `TSAN_OPTIONS="suppressions=..."` 掩盖竞争。
6. **严禁以 `tzset()` 预热宣称竞态已解决：** 启动阶段可保留/验证基线 `tzset()`，但其对未插桩 `libc` 竞态的影响保持 `TO_VALIDATE`，不得标为 `PASS`。
7. **严禁使用 `archive_write_disk` / `archive_read_disk` / `archive_read_extract*`：** 磁盘安全写入与目录遍历只归属 `Filesystem Adapter + Security Layer`（`ADR-0006`；`0.1` 尚不实现业务提取/写盘）。
8. **严禁调用 `archive_read_support_format_all()`**（以及 `archive_read_support_filter_all()` / `by_name` / `by_ext`）。
9. **严禁触发 `libarchive` 外部命令回退（`*_program()`）：** 所有过滤器/格式加载须严格执行 `P0-04` 双锁守卫（前置 `archive_*_version() != NULL` + 返回 `!= ARCHIVE_OK` 立即销毁句柄）。
10. **公共 C API 不得暴露第三方或平台句柄：** `include/arcx/`（含 C++ `extern "C"` 兼容头）绝不出现 `<archive.h>` 类型、`FILE *`、`int fd` 或 Windows `HANDLE`；全面采用 Opaque 指针、版本化 `struct_size`/`version` 结构体与 `arcx_path_view`。
11. **能力状态诚实原则：** 未通过 L4 微型运行探针及契约测试的能力必须报告 **`UNKNOWN`**、**`LIMITED`** 或 **`UNSUPPORTED`**（或策略 **`DISABLED`** / 环境 **`UNAVAILABLE`**），严禁仅凭版本号或宏虚报 **`SUPPORTED`**。

---

## 任务拆分矩阵（依赖拓扑）

```text
P1-01 (CMake+Ninja+符号导出+版本)
  ├──> P1-02 (arcx_context+arcx_path+错误模型+C API草案)
  │      ├──> P1-03 (Backend Manager+静态注册+四层探测)
  │      └──> P1-05 (零依赖流式JSON writer)
  │             │
  └─────────────┴──> P1-04 (doctor / backends / formats 诊断接口 & CLI骨架)
                       └──> P1-06 (单元测试 + C11/C++17消费者 + ASan/UBSan + CI)
```

---

### `P1-01`：CMake + Ninja 构建系统、静态库和动态库、符号导出、版本模型

- **涉及文件：**
  - `CMakeLists.txt`（顶层工程构建定义，替代仅 Phase 0 骨架的状态）
  - `cmake/ArcxCompilerWarnings.cmake`、`cmake/ArcxSanitizers.cmake`、`cmake/ArcxDependencies.cmake`
  - `include/arcx/export.h`、`include/arcx/version.h`
  - `src/libarcx/libarcx.map`（Linux ELF GNU ld/lld 版本脚本，仅导出 `arcx_*`）
  - `src/libarcx/core/version.c`
  - `packaging/arcxConfig.cmake.in`、`packaging/arcx.pc.in`（含 `Libs.private` / `Requires.private`）
- **模块依赖：**
  - 无前置内部模块依赖（整个工程的构建与 ABI 边界基石）；参照 `P0-01`、`P0-09`、`P0-11` 验证过的 GCC/Clang/MSVC 参数。
- **具体实现目标：**
  1. 配置 `CMake 3.20+` + `Ninja`，强制全局 C11（`CMAKE_C_EXTENSIONS OFF`）；默认关闭所有隐式编译器扩展。
  2. 定义规范目标 `arcx::libarcx_shared`（`libarcx.so` / `arcx.dll` / 未来 `.dylib`）、`arcx::libarcx_static`（`libarcx.a` / `arcx_static.lib`）、`arcx::libarcx` 别名与 `arcx::cli` 骨架。
  3. 强制默认隐藏内部符号（`C_VISIBILITY_PRESET hidden`、`VISIBILITY_INLINES_HIDDEN ON`），Linux 使用 `--version-script=libarcx.map`，Windows 通过 `ARCX_BUILDING_DLL` / `ARCX_STATIC` 严格控制 `__declspec(dllexport)`/`__declspec(dllimport)`，禁止全局通配 `.def`。
  4. 提供构建选项 `ARCX_DEPENDENCY_MODE=SYSTEM|PORTABLE`、`ARCX_BUILD_SHARED`、`ARCX_BUILD_STATIC`、`ARCX_BUILD_CLI`、`ARCX_BUILD_TESTS`、`ARCX_SANITIZER=NONE|ASAN_UBSAN|TSAN`。
  5. 实现 `0.1.0-dev`（非冻结）语义版本查询与 ABI 检查结构（`VERSION` / `SOVERSION=0.1`），确保与静态/动态链接消费端一致。
- **测试用例：**
  - Linux (`GCC` & `Clang`) 与 Windows (`clang` & `MSVC cl`) 同时构建共享库与静态库；
  - Linux 执行 `nm -D --defined-only` / `readelf --dyn-syms` 验证动态导出表仅包含公开 `arcx_*` 符号且无第三方 `archive_*` 或内部私有函数泄露；
  - Windows 执行 `llvm-readobj --coff-exports`（或 `dumpbin /exports`）校验导出表仅含规定 `arcx_*` 符号；
  - `ctest` 校验 `ARCX_STATIC` 静态链接消费端与动态链接消费端不产生符号重复或缺少 `__imp_` 链接错误。
- **验收标准：**
  - 在严格警告选项（`-Werror` / `/WX`）下零警告通过 CMake 配置、构建和安装到临时 `CMAKE_INSTALL_PREFIX`；
  - 导出符号审计 100% 匹配受控白名单；
  - 构建系统未生成或依赖隐式 `/tmp` 预存外部目录。
- **完成定义（DoD）：**
  - 代码合入仓库基线；Linux (`GCC` + `Clang`) 与 Windows (`clang` + `cl`) 双平台构建与符号导出测试全部日志留存通过；`arcxConfig.cmake` 与 `arcx.pc` 安装测试通过。
- **潜在风险：**
  - Windows MinGW vs MSVC target 下 DLL import-lib 参数差异（`--out-implib` vs `/IMPLIB:`，已于 `P0-11` 实证须按目标三元组分支处理）；
  - `ARCX_DEPENDENCY_MODE=SYSTEM` 下若未谨慎隐藏传递依赖，Linux `libxml2`/`libstdc++` 或符号污染可能从 `libarchive` 静态链接时渗出（须严守 `-fvisibility=hidden` 与 `.map` `local: *;`）。

---

### `P1-02`：分批实施 `P1-02A`（Context / Error / Cancellation，`PASS`）与 `P1-02B`（`arcx_path` / `collision_key`，**`ACCEPTED / PASS`**）

> **分批拆解说明：**
> - **`P1-02A` / `P1-02A-R1`（技术实现与云端 CI 已验收 `PASS`）：** 仅覆盖 `include/arcx/{arcx.h,types.h,error.h,context.h}`、`src/libarcx/core/{error.c,error_internal.h,context.c}`、`src/libarcx/platform/{platform.h,platform_posix.c,platform_win32.c}` 与 30 符号精确白名单（取消状态原子原语收敛于 `core/context.c` + `platform/`，不单独拆空 `cancel.c`）；**不引入 `utf8proc` / `libarchive` / `arcx_path`**，`ARCX_API_FROZEN == 0`。`R1` Commit `f06a1b1`（Run [`47489750592`](https://github.com/xiaokanchengyang/arcx-/actions/runs/47489750592)）、`cfb4f19`（Run [`47491989438`](https://github.com/xiaokanchengyang/arcx-/actions/runs/47491989438)）与 Final Closure Commit `5acca86`（Run [`47509815775`](https://github.com/xiaokanchengyang/arcx-/actions/runs/47509815775)）已全部通过 GitHub Actions 四平台（云端 Windows `LLVM 22.1.8`）及本地四工具链（本地 Windows `LLVM 23.1.4`、`7/7` CTest、30/30 ELF/PE、C11/C++17、`pkg-config --static`、`ASan+UBSan`、零 suppression `TSan`）。
> - **`P1-02B`（`ACCEPTED / PASS` —— 代码基线 `f87a0c4`，Run [`48932776888`](https://github.com/xiaokanchengyang/arcx/actions/runs/48932776888) 四平台全绿，分支 `phase1-p1-02b-path-engine`）：** 依据 [`P1_02B_PATH_ENGINE_DESIGN_REVIEW.md`](P1_02B_PATH_ENGINE_DESIGN_REVIEW.md)、[`P1_02B_COMPLETION_REPORT.md`](P1_02B_COMPLETION_REPORT.md) 与 `ADR-0009 Rev.1–Rev.3` 已完成全部 5 个子阶段（严格维持 `ARCX_API_FROZEN == 0` 与精确 30 导出符号不变）：
>   - `P1-02B-01`: `utf8proc 2.12.0`（commit `79cdd5a` / Unicode `18.0.0` / MIT + Unicode Data License；官方 Release 资产 `SHA-256 = a393fbef...`）`scripts/prepare_utf8proc.{sh,ps1}`、CMake Linux `SYSTEM`/`PORTABLE` 与 Windows `PORTABLE` (`SYSTEM = UNSUPPORTED`, `-DUTF8PROC_STATIC` 零导出泄漏) 接入与许可证/SBOM 归档；
>   - `P1-02B-02`: `arcx_path_input`、`arcx_path_view`（不含 `collision_key`，`encoding` 去歧义）、`arcx_prepared_path`、双正交策略枚举、早快照 13 步路径解析（含 `///` 先行与 `COM¹²³`/`LPT¹²³` 上标及主干尾空格保留名）与 RFC-3629 UTF-8 严检；
>   - `P1-02B-03`: 唯一选型 Robin Hood Open Addressing + OS CSPRNG 128-bit 密钥 SipHash-2-4（硬探针上限 `64` + 负载 `0.70` + 三类独立计数）与两阶段事务性目录树 Trie 碰撞引擎（`POSIX_BYTES` / 保守近似 `NTFS_WIN32` / `MACOS_APFS` / `CROSS_STRICT`）、迭代销毁及 `1101`–`1502` 错误子码注册表；
>   - `P1-02B-04`: `20×4` 矩阵 + `S-01`～`S-23` 全量安全/SipHash 向量/OOM 故障注入/Fuzz 语料测试、30/30 精确导出白名单审计与 C11/C++17 消费者；
>   - `P1-02B-05`: Linux `SYSTEM`/`PORTABLE` + Windows `PORTABLE`/`SYSTEM-FATAL` 本机及 GitHub Actions Run [`48932776888`](https://github.com/xiaokanchengyang/arcx/actions/runs/48932776888) 四平台全绿验收与报告/清单归档（macOS `APFS` 实卷继续 `DEFERRED`）。

- **涉及文件：**
  - `include/arcx/arcx.h`、`include/arcx/types.h`、`include/arcx/error.h`、`include/arcx/context.h`
  - `src/libarcx/core/context.c`、`src/libarcx/core/error.c`、`src/libarcx/core/error_internal.h`（`P1-02A` 已实现）
  - `src/libarcx/path/path_internal.h`、`src/libarcx/path/arcx_path.c`、`src/libarcx/path/collision_key.c`（`P1-02B` 已实现与验收 `PASS`）
  - `src/libarcx/platform/platform.h`、`src/libarcx/platform/platform_posix.c`、`src/libarcx/platform/platform_win32.c`（`P1-02A/P1-02B` 原子取消标志、单调时钟、平台错误码与 OS CSPRNG 原语，不含写盘与业务归档逻辑）
- **模块依赖：**
  - 依赖 **`P1-01`**（头文件导出宏与 C11/C++ 头文件结构）；路径组件碰撞键计算依赖经核准的 `utf8proc` 规则（对照 `P0-10`）。
- **具体实现目标：**
  1. 设计并实现**未冻结**公开 C11/C++17 兼容头文件草案（全面 `extern "C"`、无 `libarchive`/OS 句柄、Opaque 指针 `arcx_context`/`arcx_error`/`arcx_operation_result`、首置 `uint32_t struct_size` + `uint32_t version` 配置结构体）。
  2. 实现 `arcx_context_create()` / `arcx_context_destroy()` 生命周期与一次性全局引导 `arcx_global_init()`（遵循 `0.1` 单线程上下文边界与禁止多 Context 并发 ZIP 头部约定；绝不将可选 `tzset()` 标为竞态解决）。
  3. 实现 `arcx_context_request_cancel(ctx)` 跨线程原子标志与单调时钟截止时间追踪，严格遵守“仅此接口可跨线程安全调用”。
  4. 实现正交错误模型：`arcx_result_status`（`OK`, `PARTIAL_SUCCESS`, `CANCELLED`, `ERROR`）与 `arcx_error_category` / `os_code` / `stage` / `warnings` 明细（含 Windows `5`/`32` 错误码抽象映射规则接口），严格分离 `out_error` 与 `warnings`。
  5. 实现纯粹输入描述符 `arcx_path_input`、只读借用输出视图 `arcx_path_view`（`raw_bytes`, `raw_len`, `encoding`, `display_utf8`，**不含 `collision_key`**）与内部路径准备结果 `arcx_prepared_path`（双正交内部枚举 `arcx_path_syntax_policy` + `arcx_path_collision_policy`、逐组件碰撞键与 SipHash 事务性目录树 Trie 索引）：保持 `raw_bytes` 绝对不可变，实现 RFC-3629 UTF-8 严检、`\xHH` 安全展示转义、归档唯一 `/` 路径语法与拒收 `\`（含全分隔符 `///` 优先拦截与 `COM¹²³`/`LPT¹²³` 上标/主干空格保留名校验），以及 `POSIX_BYTES` / 保守近似 `NTFS_WIN32` / `MACOS_APFS` / `CROSS_STRICT` 四策略映射与 `1101`–`1502` 错误子码注册表。
- **测试用例：**
  - 结构体尺寸/版本防越界与零初始化测试（错误 `struct_size` 必须安全拒绝并报 `ARCX_ERR_INVALID_ARGUMENT`）；
  - 跨线程压测 `arcx_context_request_cancel()`（ASan/UBSan + TSan 验证：工作线程轮询取消状态与外部线程触发取消零数据竞争）；
  - `arcx_path` 测试复刻 `P0-10` 全量 20 组路径案例（NFC/NFD、大小写折叠、Windows 保留名 `CON`/`NUL.txt`/`COM¹` 边界、尾点空格、非 UTF-8 POSIX 字节、文件路径 vs 目录前缀碰撞）；
  - 错误对象生命周期测试（确保调用方无 `free()` 混淆，错误信息不含敏感串）。
- **验收标准：**
  - 所有公共头文件可用纯净 `-std=c11 -Werror` 与 `-std=c++17 -Werror` 直接 `#include` 并无警告通过编译；
  - `include/arcx/` 中 `grep` 检测零 `#include <archive.h>`、零 `<windows.h>`、零 `FILE *`、零 `int fd`、零 `HANDLE`；
  - 跨线程取消与 `arcx_path` 全部单元测试通过率 100%。
- **完成定义（DoD）：**
  - 完成代码、头文件路径与单元测试并入；ASan+UBSan 零泄漏零未定义行为；文档注明 API 草案仍属 `TO_VALIDATE / 未冻结`。
- **潜在风险：**
  - MSVC / C11 在 `__STDC_NO_THREADS__` 下缺 `<threads.h>` 与 `<stdatomic.h>` 版本兼容风险（必须完全通过 `platform/` 原语隔离 `Interlocked*` / `__atomic_*` / `pthread_mutex_t`）；
  - `arcx_path` 不慎在创建展示名或规范化键时篡改 `raw_bytes`（须加内存只读断言检查原始字节逐字节相等）。

---

### `P1-03`：`Backend Manager`、静态注册表、四层能力探测（**`P1-03-01` 已正式验收 `ACCEPTED / PASS`；`P1-03-02` 尚未开始，待 8 符号审批**）

> **阶段拆分与门禁（`C2-05`）：**
> - **`P1-03-00`–`R2-C1`（设计基线 `df91476`，Run `48944499124` 仅验证既有 `P1-02B`）：** 设计主体已推送（[`P1_03_BACKEND_MANAGER_DESIGN.md`](P1_03_BACKEND_MANAGER_DESIGN.md)、[`ADR-0012`](docs/decisions/ADR-0012-backend-manager.md)、[`DECISION_LOG.md`](tests/phase1/p1_03_design/DECISION_LOG.md) `D-BM-01`–`D-BM-17`、[`DEPENDENCY_FEASIBILITY.md`](tests/phase1/p1_03_design/DEPENDENCY_FEASIBILITY.md)），并完成 `C2-01`–`C2-06` 勘误。
> - **`P1-03-01`（`ACCEPTED / PASS` — 仅依赖工程，已完成 `R3` 及 `R4-C3-F2` 8/8 闭环）：** 已完成 `zlib 1.4` / `zstd 1.5.7` / `xz 5.8.5` / `lz4 1.10.0` / `bzip2 1.0.8`（官方 `SHA-512`）与 `libarchive 3.8.11` 离线准备、隔离静态构建、`Arcx::LibArchive` / `Arcx::ZlibStatic` 等 Imported Target、SPDX 2.3 SBOM/许可证归档与 `tests/phase1/p1_03_01_dependencies/` smoke test（**未创建公共 API 或修改 30 导出白名单**；保留 `f9fc3cc`、`R1` `bdf9f62`、`R2` `1f6dd14` 与 `R4`–`R4-C3-F1` 修订记录；`R3` `6335db8` 取得 [`49280825916`](https://github.com/xiaokanchengyang/arcx/actions/runs/49280825916) 8/8 `PASS`，随后 `R4-C3-F2` `433459f3aabb139f19404639c5b9df2e088deef8` 取得 Run [`49726913464`](https://github.com/xiaokanchengyang/arcx/actions/runs/49726913464) 全 **8/8 Job `PASS`**，全平台统一 `LLVM 23.1.7` + SHA-256 并关闭 **`OPEN-CI-01`**，详见 [`P1_03_01_DEPENDENCY_REPORT.md`](P1_03_01_DEPENDENCY_REPORT.md) 与 [`P1-03-01-R4-CLOSE.md`](P1-03-01-R4-CLOSE.md)）。
> - **`P1-03-02`～`P1-03-04`（`PLANNED` — `P1-03-02 DESIGN CONDITIONS RESOLVED / READY FOR FORMAL EXTERNAL APPROVAL`；`COND-01`–`COND-04` 已全部 `RESOLVED`，审查建议 [`P1-03-02-EXTERNAL-REVIEW.md`](P1-03-02-EXTERNAL-REVIEW.md) 为 `APPROVED WITH CONDITIONS`，当前 `API APPROVAL = PENDING_APPROVAL`）：** 获正式批准后实现 `Backend Manager`、L1–L4 探针、`T-BM-01`–`T-BM-15` 与 CI 验收。

- **拟涉及文件（`P1-03-00-R2` 尚未创建 C 源码/头文件）：**
  - `include/arcx/capability.h`（拟议公共草案：8 个符号均处于 `PROPOSED_NOT_IN_WHITELIST`）
  - `src/libarcx/capability/capability.c`、`src/libarcx/capability/capability_internal.h`
  - `src/libarcx/backend/backend_manager.c`、`src/libarcx/backend/backend_internal.h`
  - `src/libarcx/backend/libarchive_adapter.c`（严格仅限依赖版本与内存 L4 探针，**绝不实现读取/提取/写盘业务**）
- **模块依赖：**
  - 依赖 **`P1-01`**（依赖模式选项与构建宏）和 **`P1-02`**（`arcx_context`、`arcx_error` 模型）。
- **具体实现目标：**
  1. 实现 `ADR-0004` 静态后端注册表（`0.1` 仅注册 `libarchive` 适配器元数据与只读探测入口；外部进程适配器保持 `DEFERRED` 状态占位且禁止调用）。
  2. 实现 `CAPABILITY_MODEL.md` **四层能力探测框架（L1 编译宏 -> L2 运行时 `archive_*_version()` 符号 -> L3 版本已知规则表 -> L4 纯内存微型操作探针）**，每项 `(format_id, filter_id, operation)` 严格附带 `state`（`SUPPORTED` / `LIMITED` / `UNSUPPORTED` / `DISABLED` / `UNAVAILABLE` / `UNKNOWN`）、`confidence`（`HIGH` / `MEDIUM` / `LOW`）与 `evidence_source`。
  3. 强制执行 **`P0-04` 双锁守卫**与禁令：探测/实例化探针严禁调用 `archive_read_support_format_all()`、`archive_read_support_filter_all()`、`by_name`、`by_ext`、`*_program()`、`archive_write_disk`、`archive_read_disk`；凡缺少原生库（`archive_*_version() == NULL`）立即标 `UNAVAILABLE`；凡返回 `ARCHIVE_WARN` 者必须立即 `archive_*_free()` 并**保存真实错误信息**，统一分类为 `UNAVAILABLE`（缺原生库/确认外部回退）或 `UNSUPPORTED`/`LIMITED`（选项/配置/功能告警），绝不一律标 `UNAVAILABLE`。
  4. 实诚编码已验证已知边界：
     - `tar_ustar` write = `LIMITED`；
     - `zip` `stream_read` = `LIMITED`、`zip` write `hdrcharset=BINARY` = `UNSUPPORTED`、`zip_zstd` 写入标记需兼顾互操作警告且惰性/缓存 L4 探针；
     - `7zip` `stream_read` = `UNSUPPORTED`；
     - `ZipCrypto` write = `DISABLED`，`0.1` 加密写入 = `DISABLED`；
     - `max_codec_memory_bytes` 通过 `libarchive` 路径对 `xz`/`lzma`/`lzip`/`7z`/`zipx` = **`UNSUPPORTED`**，`zstd` = **`LIMITED` (128 MiB)**，`gzip`/`bzip2`/`lz4` = **`SUPPORTED`**；**且调用方 Context 预算限额（`max_codec_memory_bytes`）绝不污染全局固有能力缓存**；
     - `MULTITHREAD`（`zstd` / `xz`）与 `COMPRESSION_LEVEL` 仅凭选项接受一律保持 **`LIMITED`**（`THREAD_OPTION_ACCEPTED` / `OPTION_ACCEPTED`）；未运行实探或未知组合强制标 **`UNKNOWN`**，禁止自动晋升 `SUPPORTED`。
- **测试用例：**
  - **禁止接口扫描/链接审计：** 验证目标二进制中不存在 `archive_write_disk_*`、`archive_read_disk_*`、`archive_read_support_format_all`、`archive_read_support_filter_all`、`_program` 符号引用（`nm -u`）；
  - **双锁守卫与外部回退测试（对照 `P0-04`）：** 验证 `lrzip`/`grzip`/缺失原生库过滤器的 L4 探测严格返回 `UNAVAILABLE` 且 `0 execve`/`0 fork`；
  - **可信度降级与约束拒绝对照测试：** 验证未做 L4 探针的模拟后端条目最高标为 `UNKNOWN` 或 `LIMITED`；验证 `max_codec_memory_bytes` 对 `xz` 报告 `UNSUPPORTED` 而非 `SUPPORTED`；
  - **探针副作用与延迟测试：** 验证 L4 内存探针不在当前工作目录及 `/tmp` 产生任何磁盘文件。
- **验收标准：**
  - 能力状态、可信度及原因描述与 `PHASE0_RESULTS.md`（`P0-02`–`P0-05`）100% 一致，无任何虚假 `SUPPORTED`；
  - 二进制未引入禁止的 `libarchive` API 符号，运行期 `strace`（Linux）确认 `0 execve`/`0 fork` 与 `0` 临时文件残余。
- **完成定义（DoD）：**
  - `Backend Manager` 与 L1–L4 探测框架通过全部契约测试并在 ASan/UBSan 下无泄漏通过；与 `P1-04` 完成联调。
- **潜在风险：**
  - 探针构造开销过大（如 `zip_zstd` 内存探针单次约 31 ms）：须实现进程级/上下文受控探测缓存与按需探测标志（`L4 lazy/cached probe`），避免每次调用重复高开销初始化；
  - 运行期系统动态库版本与编译期头文件版本不一致（须以 `L2` 运行时符号为准而非信任 `L1` 宏）。

---

### `P1-04`：`doctor`、`backends`、`formats` 基础诊断接口

- **涉及文件：**
  - `include/arcx/archive.h` 或 `include/arcx/diag.h`（仅暴露 `doctor`、`backends`、`formats` 只读诊断查询结构体与接口，**不包含 extract/compress 执行函数实现**）
  - `src/libarcx/core/diag.c`
  - `src/cli/main.c`、`src/cli/cmd_diag.c`（最小 `arcx` CLI 骨架：仅实现 `--version`、`doctor`、`backends`、`formats` 与 `--json` / 人类可读输出调度）
- **模块依赖：**
  - 依赖 **`P1-02`**（上下文/错误模型）、**`P1-03`**（四层能力与后端查询）和 **`P1-05`**（JSON 序列化输出）。
- **具体实现目标：**
  1. 在 `libarcx` 层提供结构化诊断查询 API（严格 Opaque / 版本化只读结果对象 + `*_free()`），供任意调用方查询：
     - `doctor`：系统环境概览（OS、架构、宿主 `CODESET` / `LC_CTYPE` 是否满足 UTF-8 及 `OPEN-01`/`OPEN-02` 风险提示：如无并发 ZIP 头部支持、非 UTF-8 PAX 回退警告）、运行时链接库版本及四层自检摘要；
     - `backends`：静态注册后端列表、链接状态、`libarchive` 运行时版本号、构建依赖模式（`SYSTEM` vs `PORTABLE`）及已知限制；
     - `formats`：全部 Tier-1 容器/过滤器针对各 `operation`（`read`/`write`/`list`/`test`/`stream_read`/`stream_write`）与特性的 `state` / `confidence` / `evidence_source` / `reason`。
  2. 在 `arcx` CLI 层实现 `arcx doctor [--verbose] [--json]`、`arcx backends [--verbose] [--json]`、`arcx formats [--capabilities] [--json]`：
     - 严格遵守流分离：`--json` 时仅向 `stdout` 输出单根 JSON，`stderr` 输出诊断警告；
     - 非诊断类业务命令（`compress`/`extract`/`list`/`test`/`detect`）若误传，在 `0.1` 中返回清晰 `ARCX_ERR_UNSUPPORTED` / 占位提示（绝不私自触发 `libarchive` 业务代码）。
- **测试用例：**
  - CLI 执行 `arcx doctor`、`arcx backends`、`arcx formats --capabilities`（文本与 `--json` 双模式）退出码检验（成功=`0`，无效参数=`2`）；
  - 不同环境变量测试（如模拟 `LC_CTYPE=C`）：验证 `doctor` 准确如实报告非 UTF-8 `CODESET` 提醒而不崩溃、不调用 `setlocale()`；
  - 验证 `arcx formats --capabilities --json` 精确输出 `tar_ustar` (`LIMITED`)、`7zip` `stream_read` (`UNSUPPORTED`)、`ZipCrypto` write (`DISABLED`)、`xz` `codec_memory_limit` (`UNSUPPORTED`)。
- **验收标准：**
  - 所有诊断信息直接源自 `P1-03` 探测输出，零硬编码假能力；
  - CLI 仅通过公开 `include/arcx/` 调用 `libarcx`，未直接引用 `src/libarcx/` 内部头文件或 `<archive.h>`。
- **完成定义（DoD）：**
  - C API 与 CLI 三项诊断指令在 Linux 与 Windows 均可正常运行输出一致且合法的结构化结果。
- **潜在风险：**
  - CLI 不小心直接 `#include` 内部结构造成依赖 DAG 逆转（必须在独立目标 `arcx::cli` CMake 配置中**只暴露**公共 `include/` 目录做编译隔离强制防错）。

---

### `P1-05`：零依赖流式 JSON writer（`READY_FOR_INDEPENDENT_REVIEW`）

- **完成状态：** 最终源码提交 `c5e8cb7a0d02cfc0ceecfcdbff07bd04371766bc`（覆盖 `src/libarcx/core/json_writer.h`、`src/libarcx/core/json_writer.c`、`tests/unit/test_json_writer.c` 与 `scripts/verify_p1_05_json.py`）已完成 `create_buffer()` 空缓冲区及不变量前置校验（`B1`–`B10`）、永久 `sink_failed`、Callback 不可回滚 `reset()`、`ARCX_ERR_RESOURCE_LIMIT`/`ARCX_ERR_INTERNAL`/`ARCX_ERR_IO` 错误分类、Python `parse_constant` 拒绝 `NaN`/`Infinity`、`envelope_end()` 容器守卫及 Buffer 借用契约；已取得 Run [`49996390293`](https://github.com/xiaokanchengyang/arcx/actions/runs/49996390293) `8/8 PASS` 及本地 Linux GCC/Clang/ASan+UBSan/TSan `12/12`、C11/C++17 消费者 `6/6` 与 `30/30` ELF 白名单（`ARCX_API_FROZEN == 0`，未提前实现 `P1-04` CLI），等待独立技术审查，详见 [`P1_05_COMPLETION_REPORT.md`](P1_05_COMPLETION_REPORT.md)。
- **涉及文件：**
  - `src/libarcx/core/json_writer.h`（库/CLI 内部复用模块，不新增第三方依赖）
  - `src/libarcx/core/json_writer.c`
- **模块依赖：**
  - 仅依赖 **`P1-01`** 编译基线及 **`P1-02`** 的错误传播、`arcx_path_view` 模型与 UTF-8 合法性校验器；**零外部 JSON 库依赖**。
- **具体实现目标：**
  1. 实现轻量状态机驱动的流式严格 JSON 写出器（向调用方提供的回调 sink 或受控内存增长缓冲输出，支持对象/数组嵌套状态栈检查、逗号分隔符自动维护与错误粘滞捕获）。
  2. 严格遵从 **RFC 8259**：
     - 字符串必须经过严格 UTF-8 校验，对非法的孤立代理/断字节/超长编码拒绝直接写入未转义原始字节；
     - 严格转义 `"`、`\`、`\b`、`\f`、`\n`、`\r`、`\t` 以及全部 `U+0000`–`U+001F` 控制字符为小写 `\u00xx`。
  3. 依据 [`JSON_OUTPUT_SPEC.md`](docs/06-interface/JSON_OUTPUT_SPEC.md) 实现统一信封辅助与 `JsonPath` 序列化（`display_utf8`、`encoding`、`raw_hex`）：对于非 UTF-8 POSIX 字节确保无损输出小写十六进制 `raw_hex`；支持 `schema_version`、`arcx_version`、`command`、`status`、`exit_code`、`data`、`warnings`、`errors`。
- **测试用例：**
  - 边界与对抗字符串测试：空串、引号与反斜杠嵌套、`\0`（按显式长度处理）及全部 `0x01`–`0x1F` 控制字节、多字节 CJK / Emoji（4 字节 UTF-8）、截断 UTF-8 / `0xFF` 非 UTF-8 原始路径字节；
  - 格式校验测试：使用 Python `json.loads()` / 独立严格 JSON parser 在 CI 中对 `doctor --json`、`backends --json`、`formats --json` 及对抗单元测试输出做全量解析与 schema 关键字段校验；
  - 嵌套状态错误测试：不匹配 `end_object`/`end_array` 或内存上限溢出能安全返回 `ARCX_ERR_INTERNAL`/`ARCX_ERR_RESOURCE_LIMIT` 且无缓冲区越界。
- **验收标准：**
  - 零第三方依赖库链接；通过所有 RFC 8259 转义、错误 UTF-8 与 `JsonPath` 测试；ASan + UBSan 下百万级事件流写出零内存泄漏与越界。
- **完成定义（DoD）：**
  - 代码并入，全量单元测试及与 `P1-04` 联动的严格 JSON 解析验证通过。
- **潜在风险：**
  - 遗漏嵌套逗号或截断时状态机仍继续写出造成非法 JSON（必须采用显式深度栈 + 粘滞错误标志，任何写错误后终止后续写入并返回错误）。

---

### `P1-06`：单元测试、C11/C++17 消费者示例、ASan/UBSan 和 CI

- **涉及文件：**
  - `tests/unit/`（`test_version.c`, `test_context_cancel.c`, `test_error_model.c`, `test_arcx_path.c`, `test_json_writer.c`, `test_capability_probe.c`）
  - `tests/abi/`（`consumer_c11.c`, `consumer_cpp17.cpp`，独立编译目录/独立 `target_include_directories` 仅含 `include/` 验证）
  - `tests/cli/`（`test_diag_cli_json.py` / shell+PowerShell 校验脚本）
  - `examples/`（`c11_doctor_example.c`, `cpp17_capabilities_example.cpp`）
  - `.github/workflows/ci.yml`（或配套本地统一脚本 `scripts/ci_phase1.sh` & `scripts/ci_phase1.ps1`）
- **模块依赖：**
  - 依赖 **`P1-01`**–**`P1-05`** 全部 `0.1` 骨架模块。
- **具体实现目标：**
  1. 搭建 `CTest` 统一测试套件，覆盖 `P1-02`–`P1-05` 全模块单元测试与故障路径断言。
  2. 提供独立构建与链接的 C11 与 C++17 消费者示例（涵盖动态库 + 静态库双模式），证明 `include/arcx/` 头文件纯净且 ABI 布局安全。
  3. 落地可执行质量流水线（延续 `P0-12` 严谨原则）：
     - Linux：GCC `-Werror`、Clang `-Werror`、Clang ASan+UBSan (`detect_leaks=1:halt_on_error=1`)、TSan（仅测 `arcx_context_request_cancel` 等零 suppression 用例，**绝不添加任何 TSan suppression 文件**）、`clang-tidy` 双门禁（工具执行 `== 0` 且非 Annex-K 警告 `== 0`，严格失败退出传播）；
     - Windows（`x64`）：Clang + MSVC `cl` 双编译器静态/DLL 构建 + `llvm-readobj --coff-exports` 符号检验 + CLI `--json` 回归；
     - macOS：若 CI runner 就绪则作为**实验性（`TO_VALIDATE`）**信息采集，**不提前篡改 `OPEN-03` 已决基线**。
  4. 加入 CI 静态防线检查：自动扫描源树确认 `0.1` 范围内未出现 `archive_write_disk` / `archive_read_disk` / `archive_read_support_format_all` / `*_program` 及公开头泄露句柄。
- **测试用例：**
  - 覆盖全部模块单元测试 + C11/C++17 静态/动态消费程序 + `arcx doctor/backends/formats --json` 端到端 schema 校验 + 缺失/禁用调用静态禁令门禁 + `clang-tidy` 工具故障注入检查。
- **验收标准：**
  - Linux (`GCC`, `Clang`, `ASan+UBSan`, `TSan cancel-only`, `clang-tidy` 双门禁) 与 Windows (`clang`, `MSVC cl`) `CTest` 100% 通过（0 跳过断言、0 suppression）；
  - 独立消费者示例能脱离源码内部头文件独立编译运行成功。
- **完成定义（DoD）：**
  - Phase 1 `0.1 Core Skeleton` 全量门禁在 CI 与本地脚本全绿通过；输出能力探针报告并与 `ROADMAP.md` Phase 1 退出条件核对闭环（仍保持公共 C API `未冻结` 与业务压缩/解压未启动）。
- **潜在风险：**
  - 在 `TSan` 渠道误引入 `libarchive` ZIP 并发压测导致 `OPEN-02` 冲突（必须在 Phase 1 明确：`0.1` 业务未涵盖 ZIP 归档读取/写入且禁止多 Context 并发 ZIP 头部，TSan 仅覆盖 `0.1` 真实并发边界 `arcx_context_request_cancel()`）；
  - 不同 Linux 发行版 glibc 对 C11 Annex K 警告数量差异导致 `clang-tidy` 门禁误报（延续 `P0-12` 精确按规则分类 `LINUX_GLIBC_NO_ANNEX_K_ADVISORY` + `ACTIONABLE_NON_ANNEX_K_WARNINGS == 0` 且不隐藏工具失败）。

---

## Phase 1 开工准入检查清单（待外部复审确认）

- [ ] 外部独立复审确认接受 `v1.0.5` 及本轮一致性整改结果；
- [ ] 明确确认 `OPEN-01`–`OPEN-04` 在 `0.1` 阶段的处理边界（尤其 **`OPEN-02` 在 `0.1` 禁用多 Context 并发 ZIP 头部，延迟至 `0.2+` 双 TSan 门禁解决**）；
- [ ] 正式批复授权启动 **`P1-01`–`P1-06`** 实现（不含 `0.2+` 业务读取/压缩/解压代码）。
