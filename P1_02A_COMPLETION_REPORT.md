# ARCX `P1-02A` / `P1-02A-R1` Final Closure 验收报告

- **开发分支：** `phase1-p1-02a-context-error-cancel`
- **P1-01A 基线分支 / Commit：** `phase1-p1-01a-build-system` (`858f6921739b1c8e1c7b6a6b48b63ea871683706`)
- **`P1-02A-R1` 核心修复 Commit / CI：** `f06a1b1` (`f06a1b1a6c074a265fd62319cc0ed8b978bef239`) -> Actions Run [`47489750592`](https://github.com/xiaokanchengyang/arcx-/actions/runs/47489750592) (**四平台全绿 `PASS`**)
- **已验收归档基线 HEAD / CI：** `cfb4f19` (`cfb4f198eb8cf36d78c07c39610dba40502f1fcd`) -> Actions Run [`47491989438`](https://github.com/xiaokanchengyang/arcx-/actions/runs/47491989438) (**四平台全绿 `PASS`**)
- **当前 Final Closure 增量状态：**
  - 新增 `arcx_error_create()` 枚举合法性严检与单测、公共 API 边界评审决策（`UNFROZEN / TO_REVIEW`）及最终文档收口；
  - **本地四工具链全量验证：** **`PASS`**（Linux `gcc 16.2.1` / `clang 23.1.5` / `SHARED`-only & `STATIC`-only / `pkg-config --static` C11 静态消费者 / `ASan+UBSan` / 零 suppression `TSan` `7/7` / 30/30 ELF 白名单，及 Windows 11 `MSVC 19.52.37029.0` / `LLVM Clang 23.1.4` `7/7` / 30/30 PE 白名单 / C11 & C++17 `find_package`）；
  - **Final Closure 提交云端 CI：** 本轮提交推送后触发 GitHub Actions 最终矩阵验证；
- **公共 C API 状态：** **`UNFROZEN`（`ARCX_API_FROZEN == 0`，`ARCX_API_DRAFT_VERSION == 1u`，`0.1.0-dev`）**
- **严格边界声明：** 仍**仅**包含 Core Context、Error Model、Cancellation 与基础 Platform 原语；**未**引入 `utf8proc`/`libarchive`，**未**实现 `arcx_path`/`collision_key`/`Backend Manager`/`JSON Writer`/`doctor`/`backends`/`formats` 或归档业务，**未**使用 TSan suppression；所有 `P1-01A` 原始日志（`tests/phase1/p1_01a_reports/`）保持原样。

---

## 1. Final Closure 增补修订清单（基于 `cfb4f19`）

| 任务 | 修复 / 决策内容 | 涉及文件 |
|---|---|---|
| **`TASK-01`（Error 枚举输入验证）** | `arcx_error_create()` 增加 `arcx_is_valid_error_category()` 与 `arcx_is_valid_os_error_domain()` 白名单校验：保留 `ARCX_ERR_NONE` 返回 `NULL` 语义；对未定义 `category` 或未定义 `os_domain` 明确拒绝并返回 `NULL`（不分配无效对象），不改变任何合法类别/OS 域/错误码映射；[`error.h`](include/arcx/error.h) 明确区分 `ARCX_ERR_NONE`、非法枚举参数与 `OOM` 返回约定；[`test_error_model.c`](tests/unit/test_error_model.c) 补齐全部 12 个合法错误类别、3 个合法 OS 域及非法枚举边界断言 | [`error.c`](src/libarcx/core/error.c)、[`error.h`](include/arcx/error.h)、[`test_error_model.c`](tests/unit/test_error_model.c) |
| **`TASK-02`（公共 API 边界决策：`UNFROZEN / TO_REVIEW`）** | 评估 `arcx_context_check_checkpoint()` 与 `arcx_context_monotonic_now_ns()`：结合 [`API_DESIGN.md`](docs/01-architecture/API_DESIGN.md) 与 [`CORE_SKELETON_DESIGN.md`](docs/01-architecture/CORE_SKELETON_DESIGN.md)，当前保留 **30/30** 精确导出白名单并正式记为 **`UNFROZEN / TO_REVIEW`**（说明见第 2 节），避免在收口期无充分依据删减或破坏已验收消费者/单测契约，留待 `P1-03`/`0.2` 执行接口落地前专项评估 | [`API_DESIGN.md`](docs/01-architecture/API_DESIGN.md)、[`CORE_SKELETON_DESIGN.md`](docs/01-architecture/CORE_SKELETON_DESIGN.md)、[`P1_02A_COMPLETION_REPORT.md`](P1_02A_COMPLETION_REPORT.md) |
| **`TASK-03`（文档与校验清单收口）** | 同步更新完成报告、计划文档、API 与骨架设计、项目状态、[`MANIFEST.md`](MANIFEST.md)（401 个受控文件）与 [`SHA256SUMS.txt`](SHA256SUMS.txt)（402 条记录：含 `MANIFEST.md` 自身，不含 `SHA256SUMS.txt` 自身），将 `f06a1b1` / `cfb4f19` 云端 CI 状态按真实 Actions 运行记录更新为 **`PASS`**，完整保留 `OPEN-01`～`OPEN-04` 与 `OPEN-CI-01` | 7 份文档及校验清单 |

---

## 2. 公共 API 边界评审决策记录（`TASK-02`：`UNFROZEN / TO_REVIEW`）

1. **当前保留理由与消费者使用场景（A 侧考量）：**
   - `arcx_context_check_checkpoint(ctx, start_ns, out_err)` 供 `0.1` 阶段验证协同取消与超时的工作线程/宿主循环（如 [`test_tsan_cancel.c`](tests/unit/test_tsan_cancel.c)、[`consumer_c11.c`](tests/consumer_smoke/consumer_c11.c)、[`consumer_cpp17.cpp`](tests/consumer_smoke/consumer_cpp17.cpp)），以及未来在工作线程内同步执行的宿主自定义 I/O 回调边界检查点调用；**线程约束：** 仅限拥有该 `ctx` 的单线程顺序调用，回调严禁重入同一 `ctx`（不得替代仅由外部线程调用的 `arcx_context_request_cancel()`）。
   - `arcx_context_monotonic_now_ns(void)` 提供无状态单调时钟查询（线程安全，失败或溢出返回 `0u`，调用方不得把 `0u` 当成合法零耗时起点），可用于外部记录操作起点 `start_ns`。
2. **内部化演进关注点（B 侧考量，留待 `P1-03`/`0.2` 冻结前审视）：**
   - 依据 [`CORE_SKELETON_DESIGN.md`](docs/01-architecture/CORE_SKELETON_DESIGN.md) 模块 1 与模块 4，当后续 `0.2+` 落地 `plan -> execute` 与 `archive` 操作引擎时，单调超时起点应由 `ctx` 内部在操作进入时自管，外部调用方长期手传原始 `uint64_t start_ns` 容易泄漏引擎执行细节。
   - **最终结论：** 在 `P1-02A`（`ARCX_API_FROZEN == 0`）不强行删除已通过四平台白名单审计的符号；**继续保留 30/30 精确公开导出集合并显式标记 `arcx_context_check_checkpoint()` 与 `arcx_context_monotonic_now_ns()` 为 `UNFROZEN / TO_REVIEW`**，待 `P1-03`/`0.2` 回调形态最终定型时决定保留或转内部接口。

---

## 3. 四平台与并发安全验收矩阵

### 3.1 GitHub Actions 云端实测（`f06a1b1` & `cfb4f19` 已全部 `PASS`）

- **`P1-02A-R1` 代码 Commit (`f06a1b1`) Run：** [`47489750592`](https://github.com/xiaokanchengyang/arcx-/actions/runs/47489750592) — **`PASS`**
- **归档同步 HEAD (`cfb4f19`) Run：** [`47491989438`](https://github.com/xiaokanchengyang/arcx-/actions/runs/47491989438) — **`PASS`**
- **Windows Clang 版本严格区分：** 云端 GitHub Actions `Windows (clang)` Runner 实际运行 **LLVM `22.1.8`**（`23.1.4` 下载返 `404` 后回退安装）；本地 Windows 11 实机实际运行 **LLVM `23.1.4`**。

| 云端 CI Job（Run `47489750592` & `47491989438`） | 环境与检查项 | 结果 |
|---|---|---:|
| **`Linux (gcc)`** | `ubuntu-latest` (`gcc` + `Ninja`)：`7/7` CTest、30/30 ELF `nm -D`、`find_package`、`pkg-config` 动/静（`pkg-config --static -lpthread` + C11 静态消费者） | **`PASS`** |
| **`Linux (clang)`** | `ubuntu-latest` (`clang` + `Ninja`)：同上全流程 + Debug `ASan+UBSan` + Debug 零 suppression `TSan` (`7/7`) | **`PASS`** |
| **`Windows (msvc)`** | `windows-latest` (`cl` x64 + `Ninja`)：`7/7` CTest、`verify_pe_exports.ps1` 30/30 PE 白名单、`find_package` C11/C++17 | **`PASS`** |
| **`Windows (clang)`** | `windows-latest`（**LLVM `22.1.8`**）：同上全流程 + 30/30 PE 白名单 + `find_package` C11/C++17 | **`PASS`** |

> **说明：** 以上云端 CI 记录对应已通过的 `f06a1b1` 与 `cfb4f19`；本轮 Final Closure（`error.c`/`error.h`/`test_error_model.c` 及收口文档）已完成本地四工具链全量实测 `PASS`，推送本轮独立 Commit 后将触发最终云端 CI 验证。

### 3.2 本地实机验证完整证据

| 验证维度 | 实测工具链版本与条件 | 覆盖内容 | 原始日志 | 状态 |
|---|---|---|---|---:|
| **Linux GCC (Final Closure)** | `gcc 16.2.1` + `cmake 4.5.1` + `ninja 1.13.2` (`-Werror`) | Release 动/静双库 + `7/7` CTest（含 `test_error_model` 非法枚举校验 & 全部 12 合法类）+ 30/30 ELF 白名单 + `install` + `find_package` + **`pkg-config --static` 静态消费者** | [`p1_02a_linux_gcc.log`](tests/phase1/p1_02a_reports/p1_02a_linux_gcc.log) | **`PASS`** |
| **Linux Clang (Final Closure)** | `clang 23.1.5` + `cmake 4.5.1` + `ninja 1.13.2` (`-Werror`) | 同上全流程 + 30/30 ELF 白名单 + `find_package` + **`pkg-config --static` 静态消费者** | [`p1_02a_linux_clang.log`](tests/phase1/p1_02a_reports/p1_02a_linux_clang.log) | **`PASS`** |
| **Linux 开关组合 (Final Closure)** | `gcc 16.2.1` (`SHARED`-only & `STATIC`-only) | 独立开关构建、`find_dependency(Threads)`、静态 `arcx.pc` `-lpthread` 及静态消费端 | [`p1_02a_linux_toggles.log`](tests/phase1/p1_02a_reports/p1_02a_linux_toggles.log) | **`PASS`** |
| **Linux ASan+UBSan (Final Closure)** | `clang 23.1.5` (`ASAN_UBSAN`, `detect_leaks=1:halt_on_error=1`) | `7/7` CTest 零内存泄漏、零未定义行为 | [`p1_02a_linux_asan_ubsan.log`](tests/phase1/p1_02a_reports/p1_02a_linux_asan_ubsan.log) | **`PASS`** |
| **Linux TSan (Final Closure)** | `clang 23.1.5` (`TSAN`, **零 suppression**) | `7/7` CTest（4 轮确定性 `CrossThreadCancel` `total_polls=9403`；不含多 Context 并发 ZIP） | [`p1_02a_linux_tsan.log`](tests/phase1/p1_02a_reports/p1_02a_linux_tsan.log) | **`PASS`** |
| **范围与边界审计 (Final Closure)** | 公共头 & `src/` 扫描 | 零 OS 句柄/私有头暴露、零 `arcx_path`/`utf8proc`/`libarchive`/Backend/JSON、`ARCX_API_FROZEN == 0` | [`p1_02a_boundary_audit.log`](tests/phase1/p1_02a_reports/p1_02a_boundary_audit.log) | **`PASS`** |
| **Windows 本地 MSVC (Final Closure)** | `Windows NT 10.0.26300.0`：`MSVC 19.52.37029.0` (`cl` x64 `/std:c11 /W4 /WX`) | Release DLL/Static/CLI + `7/7` CTest（含 `P1_02A_ErrorModel` 枚举校验、`CrossThreadCancel` `rounds=4 total_polls=2429`、`ClockFault`）+ 30/30 PE 白名单 + `install` + C11/C++17 `find_package` | [`p1_02a_r1_win_msvc.log`](tests/phase1/p1_02a_reports/p1_02a_r1_win_msvc.log)、[`p1_02a_r1_win_summary.log`](tests/phase1/p1_02a_reports/p1_02a_r1_win_summary.log) | **`PASS`** |
| **Windows 本地 Clang (Final Closure)** | `Windows NT 10.0.26300.0`：**本地 LLVM `23.1.4`** + `lld-link` + `llvm-readobj` (`-std=c11 -Werror`) | 同上全流程 + `7/7` CTest（含 `P1_02A_ErrorModel` 枚举校验、`CrossThreadCancel` `rounds=4 total_polls=4070`、`ClockFault`）+ 30/30 PE 白名单 + 全部 `find_package` 消费端 | [`p1_02a_r1_win_clang.log`](tests/phase1/p1_02a_reports/p1_02a_r1_win_clang.log)、[`p1_02a_r1_win_summary.log`](tests/phase1/p1_02a_reports/p1_02a_r1_win_summary.log) | **`PASS`** |
| **macOS `APFS` / `.dylib`** | — | 继续按 Phase 0 / `OPEN-03` 决议延期 | — | **`DEFERRED`** |

---

## 4. 保留的未解决事项（严禁标为已解决）

1. **`OPEN-01`（`PARTIAL`）：** Linux 测试环境缺失 `en_US.UTF-8` locale。
2. **`OPEN-02`（`PARTIAL` / `TO_VALIDATE`）：** `libarchive 3.8.11` ZIP `mktime`/`localtime_r` 触发 `libc` TSan 竞态告警（`0.1` 严禁多 Context 并发 ZIP 头部；`tzset()` 预热不标为已解决；`0.2+` 并发 ZIP 须过 `arcx_zip_tz_mutex` 双 TSan 零告警验证）。
3. **`OPEN-03`（`DEFERRED`）：** macOS `APFS` 实卷及 `.dylib` 验证继续延期。
4. **`OPEN-04`（`NOT_TESTED` / `PLANNED`）：** `ARCX` 命名合规检索及正式私密安全响应通道尚未建立。
5. **`OPEN-CI-01`（未解决）：** [`.github/workflows/ci.yml`](.github/workflows/ci.yml) 中 Windows CI 拉取外部 `LLVM-$ver-win64.exe` 尚未校验 `SHA-256`（存在 `23.1.4` 404 回退 `22.1.8`）；Windows 第三方依赖获取策略留待 `P1-02B` / `P1-03`。

> **停步边界：** 本轮 Final Closure 已提交并推送触发最终 CI 验收，**停止推进，不得提前进入 `P1-02B`（`arcx_path` / `utf8proc`）**。
