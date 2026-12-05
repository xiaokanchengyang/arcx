# ARCX `P1-02A` / `P1-02A-R1`（Core Context / Error Model / Cancellation）验收与修订报告

- **当前状态：**
  - **基线实现（`fc6be22`）：** 本地四工具链与 GitHub Actions Run [`47488443231`](https://github.com/xiaokanchengyang/arcx-/actions/runs/47488443231) 均 **`PASS`**。
  - **本轮技术审查修复（`P1-02A-R1`，核心代码 `f06a1b1`）：** **本地四工具链全量验证 `PASS`**（Linux `gcc 16.2.1` / `clang 23.1.5` / `SHARED`-only & `STATIC`-only / `pkg-config --static` C11 静态消费者 / `ASan+UBSan` / 零 suppression `TSan` `7/7`，以及 Windows 11 `MSVC 19.52.37029.0` / `LLVM Clang 23.1.4` `7/7` + 30/30 PE 白名单）；**`R1` 云端 GitHub Actions 矩阵待推送触发运行（`PENDING_RE_RUN`）**。
- **开发分支：** `phase1-p1-02a-context-error-cancel`
- **P1-01A 基线分支 / Commit：** `phase1-p1-01a-build-system` (`858f6921739b1c8e1c7b6a6b48b63ea871683706`)
- **已通过 CI Run 的 Commit：** `fc6be22be58473f1813b22ade73bf2b73569c3ef` -> Actions Run [`47488443231`](https://github.com/xiaokanchengyang/arcx-/actions/runs/47488443231)
- **公共 C API 状态：** **`UNFROZEN`（`ARCX_API_FROZEN == 0`，`ARCX_API_DRAFT_VERSION == 1u`，`0.1.0-dev`）**
- **严格边界声明：** 仍**仅**包含 Core Context、Error Model、Cancellation 与基础 Platform 原语；**未**引入 `utf8proc`/`libarchive`，**未**实现 `arcx_path`/`collision_key`/`Backend Manager`/`JSON Writer`/`doctor`/`backends`/`formats` 或归档业务，**未**使用 TSan suppression；所有 `P1-01A` 原始日志（`tests/phase1/p1_01a_reports/`）保持原样。

---

## 1. `P1-02A-R1` 技术审查修复清单（相对于 `fc6be22`）

| 任务 | 修复内容 | 涉及文件 |
|---|---|---|
| **`TASK-01`** | 修复单调时钟失效时的 fail-open 隐患：`arcx_core_bootstrap_once()` 检查 `arcx_plat_monotonic_now_ns() != 0`；`arcx_context_check_checkpoint()` 明确拦截 `now_ns == 0` 与 `now_ns < start_ns`（返回 `ARCX_STATUS_ERROR` + `ARCX_ERR_INTERNAL`）；POSIX/Win32 时钟换算补齐防溢出检查（OS 成功路径保证返回 `>= 1`）；新增内部白盒单测夹具 [`test_clock_fault.c`](tests/unit/test_clock_fault.c)（零导出污染）并补充 [`context.h`](include/arcx/context.h) 文档 | [`context.c`](src/libarcx/core/context.c)、[`platform.h`](src/libarcx/platform/platform.h)、[`platform_posix.c`](src/libarcx/platform/platform_posix.c)、[`platform_win32.c`](src/libarcx/platform/platform_win32.c)、[`context.h`](include/arcx/context.h)、[`test_clock_fault.c`](tests/unit/test_clock_fault.c) |
| **`TASK-02`** | 增强跨线程取消确定性：移除 Win32 `Sleep(5)`；在 POSIX（`pthread_mutex_t` + `pthread_cond_t`）与 Windows（`CRITICAL_SECTION` + `CONDITION_VARIABLE`）实现等价 `worker_polling_active` 条件变量握手；主线程严格等待 worker 实际进入轮询循环并执行 `>= 64` 次检查点后才发送 1,000 次取消请求，并连续运行 4 轮顺序 join + `reset_cancel()` 验证，保留 TSan 零 suppression | [`test_tsan_cancel.c`](tests/unit/test_tsan_cancel.c) |
| **`TASK-03`** | 修复 `pkg-config` 静态依赖声明：在 [`CMakeLists.txt`](CMakeLists.txt) 中只要 `NOT WIN32 AND ARCX_BUILD_STATIC`（含默认 `SHARED+STATIC` 与 `STATIC-only`），`ARCX_PC_LIBS_PRIVATE` 统一写入 `-lpthread`（Windows 保持空），同时保留 Shared 默认消费者洁净链接；[`verify_p1_02a_linux.sh`](scripts/verify_p1_02a_linux.sh) 与 [`.github/workflows/ci.yml`](.github/workflows/ci.yml) 增加 `SHARED+STATIC` 前缀下的 `pkg-config --static --libs` 与真实 C11 静态消费者编译运行及 `ldd` 检查 | [`CMakeLists.txt`](CMakeLists.txt)、[`verify_p1_02a_linux.sh`](scripts/verify_p1_02a_linux.sh)、[`.github/workflows/ci.yml`](.github/workflows/ci.yml) |
| **`TASK-04`** | 完善结构体初始化与 API 输入校验：移除对带潜藏 padding 结构体的 `memcmp()`，改为逐字段检查 `arcx_limits_all_fields_zero()`；`opts.flags != 0` 与 `opts.reserved0 != 0` 明确按 `ARCX_ERR_INVALID_ARGUMENT` 拒绝；`0.1` 中 `limits.max_threads == 0` 明确定义为采用单线程默认并在创建时归一化为 `1`；`arcx_context_get_limits()` 校验输出 `out_limits->struct_size` 与 `version`（`0` 或 `ARCX_API_DRAFT_VERSION`），非法时不写任何输出字段以防未来 ABI 写越界 | [`context.c`](src/libarcx/core/context.c)、[`types.h`](include/arcx/types.h)、[`context.h`](include/arcx/context.h)、[`test_context_cancel.c`](tests/unit/test_context_cancel.c) |

---

## 2. 四平台及并发安全实测矩阵

### 2.1 GitHub Actions 云端流水线实测（前置基线 `fc6be22`，Run [`47488443231`](https://github.com/xiaokanchengyang/arcx-/actions/runs/47488443231)）

- **Actions Run URL：** https://github.com/xiaokanchengyang/arcx-/actions/runs/47488443231
- **工具链严格区分说明：**
  - **GitHub Actions `Windows (clang)` Runner 实际使用 LLVM `22.1.8`**（工作流在下载 `LLVM-23.1.4-win64.exe` 返 `HTTP 404` 后回退安装 `22.1.8`）；
  - **Windows 本地实机验证实际使用 LLVM `23.1.4`**（`D:\change\LLVM\bin\clang.exe`）；两者不得混淆。
- **Pre-R1（`fc6be22`）CI 四平台结果：** `Linux (gcc)` **`PASS`**、`Linux (clang)` **`PASS`**、`Windows (msvc)` **`PASS`**、`Windows (clang, LLVM 22.1.8)` **`PASS`**；**`P1-02A-R1` 云端重跑：** **`PENDING_RE_RUN`**（提交并推送本轮修订后触发）。

### 2.2 本地实机验证完整证据（`P1-02A` 与 `R1` 原始日志均完整保留，四工具链全绿 `PASS`）

| 验证维度 | 工具链实际版本与条件 | 覆盖内容 | 原始日志 | 状态 |
|---|---|---|---|---:|
| **Linux GCC (`R1`)** | `gcc 16.2.1` + `cmake 4.5.1` + `ninja 1.13.2` (`-Werror`) | Release 动/静双库 + `7/7` CTest（含 `P1_02A_ClockFault` & 4 轮确定性 `P1_02A_CrossThreadCancel`）+ `nm -D` 30/30 精确 ELF 白名单 + `install` + C11/C++17 `find_package` + **`pkg-config --static` 真实 C11 静态消费者（含 `-lpthread` & `ldd` 检查）** | [`p1_02a_linux_gcc.log`](tests/phase1/p1_02a_reports/p1_02a_linux_gcc.log) | **`PASS`** |
| **Linux Clang (`R1`)** | `clang 23.1.5` + `cmake 4.5.1` + `ninja 1.13.2` (`-Werror`) | 同上全流程 + 30/30 精确 ELF 白名单 + `find_package` + **`pkg-config --static` 真实 C11 静态消费者** | [`p1_02a_linux_clang.log`](tests/phase1/p1_02a_reports/p1_02a_linux_clang.log) | **`PASS`** |
| **Linux 开关组合 (`R1`)** | `gcc 16.2.1` (`SHARED`-only & `STATIC`-only) | 验证仅动态库 / 仅静态库构建、`find_dependency(Threads)`、静态 `arcx.pc` `-lpthread` 及真实静态消费者链接 | [`p1_02a_linux_toggles.log`](tests/phase1/p1_02a_reports/p1_02a_linux_toggles.log) | **`PASS`** |
| **Linux ASan+UBSan (`R1`)** | `clang 23.1.5` (`-DARCX_SANITIZER=ASAN_UBSAN`, `detect_leaks=1:halt_on_error=1`) | 覆盖全部 7 项测试（`P1_01A_*` + `ErrorModel` + `ContextCancel` + 确定性 `CrossThreadCancel` + `ClockFault`），零泄漏、零未定义行为 | [`p1_02a_linux_asan_ubsan.log`](tests/phase1/p1_02a_reports/p1_02a_linux_asan_ubsan.log) | **`PASS`** |
| **Linux TSan (零 suppression, `R1`)** | `clang 23.1.5` (`-DARCX_SANITIZER=TSAN`, `halt_on_error=1:second_deadlock_stack=1`, **0 suppression 文件**) | 覆盖 `0.1` 唯一并发边界（确定性 4 轮 `worker_polling_active` 条件变量握手 + 1,000 次 `arcx_context_request_cancel()` 并发轮询，`7/7` 全过；**不**含 `0.1` 禁用的多 Context 并发 ZIP） | [`p1_02a_linux_tsan.log`](tests/phase1/p1_02a_reports/p1_02a_linux_tsan.log) | **`PASS`** |
| **范围与依赖红线审计 (`R1`)** | 公共头 & `src/` 静态扫描 | 零 OS 句柄/私有头暴露、零 `arcx_path`/`utf8proc`/`libarchive`/Backend/JSON、`ARCX_API_FROZEN == 0` | [`p1_02a_boundary_audit.log`](tests/phase1/p1_02a_reports/p1_02a_boundary_audit.log) | **`PASS`** |
| **Windows 本地 MSVC (`R1`)** | `Windows NT 10.0.26300.0`：`MSVC 19.52.37029.0` (`cl` x64 `/std:c11 /W4 /WX`) + `cmake 4.3.1-msvc1` + `ninja` + `llvm-readobj` | Release DLL/Static/CLI + `7/7` CTest（含 `P1_02A_CrossThreadCancel` `rounds=4 total_polls=4224` & `P1_02A_ClockFault`）+ `arcx.dll` & 夹具 **30/30** PE 白名单 + `install` + 全部 C11/C++17 `find_package` 消费端（前置 `fc6be22` 保留：`p1_02a_win_msvc.log`） | [`p1_02a_r1_win_msvc.log`](tests/phase1/p1_02a_reports/p1_02a_r1_win_msvc.log)、[`p1_02a_r1_win_summary.log`](tests/phase1/p1_02a_reports/p1_02a_r1_win_summary.log) | **`PASS`** |
| **Windows 本地 Clang (`R1`)** | `Windows NT 10.0.26300.0`：**本地 LLVM `23.1.4`** + `lld-link` + `llvm-readobj` (`-std=c11 -Werror`) | 同上全流程 + `7/7` CTest（含 `P1_02A_CrossThreadCancel` `rounds=4 total_polls=2479` & `P1_02A_ClockFault`）+ `arcx.dll` & 夹具 **30/30** PE 白名单 + 全部 `find_package` 消费端（前置 `fc6be22` 保留：`p1_02a_win_clang.log`） | [`p1_02a_r1_win_clang.log`](tests/phase1/p1_02a_reports/p1_02a_r1_win_clang.log)、[`p1_02a_r1_win_summary.log`](tests/phase1/p1_02a_reports/p1_02a_r1_win_summary.log) | **`PASS`** |
| **macOS `APFS` / `.dylib`** | — | 继续按 Phase 0 / `OPEN-03` 决议延期 | — | **`DEFERRED`** |

---

## 3. 保留的未解决事项（严禁标为已解决）

1. **`OPEN-01`（`PARTIAL`）：** Linux 测试环境缺失 `en_US.UTF-8` locale（`Phase 0` 保留）。
2. **`OPEN-02`（`PARTIAL` / `TO_VALIDATE`）：** `libarchive 3.8.11` ZIP `mktime`/`localtime_r` 触发 `libc` TSan 竞态告警；`0.1` 继续严禁多 Context 并发 ZIP 头部操作，`tzset()` 预热不标为已解决，`0.2+` 解锁并发须经 `arcx_zip_tz_mutex` 双 TSan 零告警验证。
3. **`OPEN-03`（`DEFERRED`）：** macOS `APFS` 大小写/NFC-NFD 实卷及 `.dylib` 动态导出表验证继续延期。
4. **`OPEN-04`（`NOT_TESTED` / `PLANNED`）：** `ARCX` 命名商标/包名冲突检查及正式私密安全响应通道尚未完成。
5. **`OPEN-CI-01`（未解决）：** [`.github/workflows/ci.yml`](.github/workflows/ci.yml) 中 Windows CI 拉取外部 `LLVM-$ver-win64.exe` 尚未执行官方 `SHA-256` 校验（且存在 `23.1.4` 404 回退 `22.1.8`）；`utf8proc` 与 `libarchive` 在 Windows 的获取策略留待 `P1-02B` / `P1-03`。

> **停步约定：** 在推送触发 `P1-02A-R1` CI 并完成 Windows 实机复测回传、归档最终 Run URL 与结果之前，**停止开发，不得提前进入 `P1-02B`（`arcx_path` / `utf8proc`）**。
