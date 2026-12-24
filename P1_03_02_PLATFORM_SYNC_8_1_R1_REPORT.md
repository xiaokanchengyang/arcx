# ARCX — Platform Sync 8.1 R1 修正与验证报告

> **状态声明：** 本报告记录 `Platform Sync 8.1 R1`（分支 `phase1-p1-03-02-prerequisites`，**最新 HEAD `e118b3906c63b726492d847d9df29a3bab567db5` [`e118b39`，最新 CI GitHub Actions Run #55 `51564313054` `8/8 SUCCESS`]**；`8.2` 测试实际动态 CI 基线 **`650a44ef5ba3d0c31148071439477aaf1d4feb94` [`650a44e`，GitHub Actions Run #54 `51291339097` `8/8 SUCCESS`]** [任务上报 CI 摘要；原始 CI 日志未存于本地仓库]；历史基线：报告基线 `f01dcca5228cfec9e9794c965fd36acd15bd8e78` [Run [`50466684685`](https://github.com/xiaokanchengyang/arcx/actions/runs/50466684685) `8/8 SUCCESS`]，收尾提交 `c0dcd97af8b80019d8f58f097c466ae5fdef5031` [GitHub Actions **Run #52** `8/8 SUCCESS`]，独立审查提交 `6b1aa5eddd829cdf15d1768f3587871d98ae351a` [GitHub Actions **Run #53** [`50793036119`](https://github.com/xiaokanchengyang/arcx/actions/runs/50793036119) `8/8 SUCCESS`]）的实际缺陷修正、Linux 本地实测证据、GitHub Actions 动态 CI 证据（含 Windows x64 Debug/Release 与 Manifest 校验）与剩余待验证项。**静态代码审查与 GitHub Actions 动态执行证据严格区分；本轮不代表外部最终批准（`8.1` / `8.2` 均 `PENDING EXTERNAL ACCEPTANCE`，非 `ACCEPTED`；`8.2` 独立代码审查已完成，见 [`8.2_INDEPENDENT_REVIEW.md`](8.2_INDEPENDENT_REVIEW.md)，`0 Critical / 0 High`）**；在外部独立审查方批准前，**严禁启动 Coordinator `8.3`/`8.4` 或 Backend Manager C 实现**。

---

## 1. 基线与提交划分

| 提交 | 说明 |
|---|---|
| `a76f1a4802627159bf27e5231610bbd326ef4e97` | 修正前基线（已将未使用的 `arcx_win_norm_err` 收入 `#if defined(ARCX_INTERNAL_TESTS)`） |
| **`5f2d632`** | `fix(platform): clear stale clock errors before monotonic reads` |
| **`c69b6b9`** | `test(platform): make condvar wake tests deterministic` |
| **`6142198`** | `test(platform): harden cross-platform sync fault coverage` |
| **`f01dcca5228cfec9e9794c965fd36acd15bd8e78`** | `docs(p1-03-02): record Platform Sync 8.1 R1 verification report`（Run [`50466684685`](https://github.com/xiaokanchengyang/arcx/actions/runs/50466684685) **`8/8 SUCCESS`**） |
| **`c0dcd97af8b80019d8f58f097c466ae5fdef5031`** | `chore(p1-03-02): finalize Platform Sync 8.1 R1 closure (CTest timeout, manifest check, CI sync)`（GitHub Actions **Run #52** **`8/8 SUCCESS`**；数字 Run ID 未在仓库中记录） |
| **`6b1aa5eddd829cdf15d1768f3587871d98ae351a`** | `docs(p1-03-02): add 8.1 independent review and update MANIFEST/SHA256SUMS`（历史基线；GitHub Actions **Run #53** [`50793036119`](https://github.com/xiaokanchengyang/arcx/actions/runs/50793036119) **`8/8 SUCCESS`**） |
| **`63d357fbdea3264753137c3d2aa9e80055c1daa1`** | `fix(platform): address 8.1 review hardening items (M-01, L-01..L-06)`（经 `79cd476` 合并） |
| **`650a44ef5ba3d0c31148071439477aaf1d4feb94`** | `chore(p1-03-02): register ContextCheckpoint CTest, sync 8.1 review fixes & manifest`（**`8.2` 测试实际动态 CI 基线**；GitHub Actions **Run #54** `51291339097` **`8/8 SUCCESS`** [任务上报 CI 摘要；原始 CI 日志未存于本地仓库]） |
| **`e118b3906c63b726492d847d9df29a3bab567db5`** | `docs(p1-03-02): add 8.2 independent review, 8.3 readiness blueprint & sync manifest`（**最新 HEAD**；GitHub Actions **Run #55** `51564313054` **`8/8 SUCCESS`** [任务上报 CI 摘要；原始 CI 日志未存于本地仓库]） |

红线保持：
- `ARCX_API_FROZEN = 0`
- `API APPROVAL = PENDING_APPROVAL`
- `EXPORT SYMBOLS = 30/30`（Linux ELF Release `30/30`；Windows x64 Debug/Release PE Run #54 `51291339097` / Run #55 `51564313054` [历史 Run #53 `50793036119`] 全部 `30/30`）
- `COORDINATOR 8.3/8.4 = NOT STARTED`（仅就绪蓝图 [`8.3_COORDINATOR_READINESS.md`](8.3_COORDINATOR_READINESS.md) + 内部头文件草案，零 `.c` 实现）
- `BACKEND MANAGER C = NOT STARTED`
- `8.2 CONTEXT CHECKPOINT`: `T-CTX-01`–`T-CTX-12` 已合并（`c20978a` / `9538f85` / `650a44e`）并通过 Run #54 `51291339097`（`8.2` 独立代码审查已完成，见 [`8.2_INDEPENDENT_REVIEW.md`](8.2_INDEPENDENT_REVIEW.md)，`0 Critical / 0 High`；`PENDING EXTERNAL ACCEPTANCE`；**`CTX-C1` 生产上层调用方集成 `NOT STARTED`**；`T-SYNC-*` 全量保持 **`PLANNED`**）
- `include/arcx/`、`src/libarcx/libarcx.map`、Round 7.3 Permit / `CLEANUP` 协议零改动。

---

## 2. 修改文件与关键函数位置

| 文件 | 关键函数 / 符号 | 位置 |
|---|---|---|
| `src/libarcx/platform/platform.h` | `arcx_plat_monotonic_now_ns()`、`ARCX_PLAT_FAULT_CLOCK_GETTIME`、`ARCX_PLAT_FAULT_CLOCK_QPF`、`ARCX_PLAT_FAULT_CLOCK_QPC`（仅 `#if defined(ARCX_INTERNAL_TESTS)`） | L217, L251–L253 |
| `src/libarcx/platform/platform_posix.c` | `arcx_plat_monotonic_now_ns()` | L812–L856 |
| `src/libarcx/platform/platform_win32.c` | `arcx_plat_monotonic_now_ns()` | L430–L506 |
| `tests/unit/test_platform_sync.c` | `test_windows_wrapper_faults()`、`test_clock_and_wait_slice()`、`test_concurrent_stress_and_uids()`、`wait_for_cond_waiters()`、`run_cond_case()`、`test_cond_signal_and_broadcast()` | L462, L587, L861, L1011, L1043, L1146 |
| `CMakeLists.txt` | `P1_03_02_PlatformSync` 新增 `set_tests_properties(... PROPERTIES TIMEOUT 60)`（Windows / POSIX 双端死锁保护） | L328–L331 |
| `scripts/verify_manifest_integrity.py` | 校验 `MANIFEST.md` 计数、`SHA256SUMS.txt` 条数、文件存在性、逐文件 SHA-256 及受控文件完整性 | 全文 |
| `docs/PROJECT_STATUS.md` | 同步 Run `50466684685` 与最新收尾 `c0dcd97` / Run #52 状态，严格区分 Release/Debug 与未验证平台 | L3, L11 |
| `MANIFEST.md` / `SHA256SUMS.txt` | 修正 `MANIFEST.md` 统计错误并重算全部真实 SHA-256 | — |

---

## 3. 缺陷成因与修复前后行为对比

### 3.1 P0：单调时钟旧错误码污染
- **成因：** `arcx_plat_monotonic_now_ns()` 在调用测试钩子或系统时钟读取（POSIX `clock_gettime()` / Win32 `QueryPerformanceFrequency()` & `QueryPerformanceCounter()`）前未清除调用线程残留的 `errno` / `LastError`；若钩子返回 `0u` 且未设置新错误码，旧的无关错误（如 `EPERM`、`ERROR_ACCESS_DENIED`）会继续残留；若钩子返回非零值，同样可能残留旧错误码。
- **修复前：** `errno = EPERM; hook() -> 0u` 返回 `0u` 且 `errno` 仍为 `EPERM`；Win32 `SetLastError(ERROR_ACCESS_DENIED); hook() -> 0u` 返回 `0u` 且 `GetLastError()` 仍为 `ERROR_ACCESS_DENIED`。
- **修复后：**
  - **POSIX：** 读取钩子指针后立即置 `errno = 0`；钩子返回非 `0u` 时再次置 `errno = 0`；钩子返回 `0u` 时保留钩子显式设置的错误（未设置则为 `0`）；注入 `ARCX_PLAT_FAULT_CLOCK_GETTIME` 时置真实注入错误并返回 `0u`；真实 `clock_gettime()` 失败时保存实际 `errno`（仅当 `0` 时兜底 `EIO`），成功时置 `errno = 0`。
  - **Windows：** 读取钩子指针后立即调用 `SetLastError(ERROR_SUCCESS)`；钩子返回非 `0u` 时清为 `ERROR_SUCCESS`；钩子返回 `0u` 时保留钩子显式设置的错误码（未设置则为 `ERROR_SUCCESS`）；注入 `QPF`/`QPC` 故障前清零后写入注入错误并返回 `0u`；真实 `QueryPerformanceFrequency()`/`QueryPerformanceCounter()` 失败时**原样保留** `GetLastError()`，不覆盖为零。

### 3.2 P1：CondVar Signal / Broadcast 测试时序不确定性
- **成因：** 原 `test_cond_signal_and_broadcast()` 依赖固定 `arcx_plat_wait_slice_ms(10u)` / `arcx_plat_wait_slice_ms(15u)` 假设等待线程已进入等待队列，在调度抖动下不具备确定性。
- **修复前：** 创建线程 -> 固定休眠 10/15 ms -> 加锁改 `ready` 并 signal/broadcast。
- **修复后：**
  - `cond_state` 增加受 `cs->mutex` 保护的 `waiters`、`abort_wait`、`woke_ready` 与 `worker_ok[]`。
  - Waiter 加锁后登记 `cs->waiters++`，在不解锁的情况下直接进入 `while (!cs->ready && !cs->abort_wait)` + `arcx_plat_cond_timedwait_ms(&cs->cond, &cs->mutex, 5000u)`。
  - 主线程通过 `wait_for_cond_waiters()`（有界单调超时 `5000 ms` + `arcx_plat_thread_yield()`，**零固定 Sleep 同步**）在 `cs->mutex` 内观察 `waiters == N`，确认全部等待者已释放锁进入等待路径后，在锁内设 `ready = 1` 并调用 `signal`/`broadcast`；随后 `join` 全部已创建线程并严格断言 `waiters == N`、`exited == N`、`woke_ready == N`、`worker_ok[i] == 1`。

### 3.3 P1：测试线程生命周期与并发退出加固
- **成因：** 原 `stress_worker` 在 `trylock` 返回 `ARCX_PLAT_TRYLOCK_ERROR` 时仍继续无限循环重试；线程创建失败路径未记录 `created_count` / 未初始化 `HANDLE` 为 `NULL` / 未及时通知已创建线程退出；`eintr_sender` 未检查 `pthread_create` 返回值再 `pthread_join`。
- **修复后：**
  - Windows `HANDLE` 数组全部显式初始化为 `NULL`；POSIX 仅 `join` `0..created_count-1`（`eintr_sender` 仅在 `cr == 0` 时 `join`）。
  - 创建失败或等待者超时立即置 `abort_flag` / `abort_wait` 并广播唤醒，回收全部已创建线程，避免未 `join` 线程或永久挂起。
  - `stress_worker` 遇到 `ARCX_PLAT_TRYLOCK_ERROR`、`lock != 0`、`unlock != 0` 或 `15 s` 单调超时立即记录失败、置 `abort_flag` 并退出。
  - Windows `WaitForSingleObject` 后额外验证 `GetExitCodeThread == 0` 与 `CloseHandle != 0`。
  - 使用 `FAIL_MSG()` 替代 `CHECK(0 && "...")` 与局部 `uint32_t exp = 0u;`，避免 MSVC `/W4 /WX` 的 `C4127` 常量条件警告。

### 3.4 P1：Windows 包装层故障注入覆盖（区分非原生 OS 错误）
- 明确标注 Windows `InitializeSRWLock`、`ReleaseSRWLockExclusive`、`Sleep` 均为 `void` 且不存在 `DestroySRWLock`，以下全部属于**包装层模拟故障（wrapper faults），不伪装为原生 OS 错误**：
  1. `Mutex Init` (`ERROR_OUTOFMEMORY`)：返 `-1`、`initialized == 0`、`primary_err == ERROR_OUTOFMEMORY`、`MUTEX_DESTROY == 0`、后续正常 `init` 成功并清零 `diag` 与 `LastError`。
  2. `Mutex Destroy` (`ERROR_BUSY`)：返 `-1`、`initialized` 保持 `1`、清除故障后正常 `destroy` 返 `0` 且 `initialized == 0`。
  3. `Mutex Unlock` (`ERROR_INVALID_HANDLE`)：返 `-1`、`MUTEX_UNLOCK` 计数 `== 1`（零重试）、清除故障后正常 `unlock` 返 `0`。
  4. `Cond Init` (`ERROR_NOT_ENOUGH_MEMORY`)：返 `-1`、`initialized == 0`、`COND_DESTROY == 0`、后续正常 `init` 成功并清零 `diag`。
  5. `Cond Destroy` (`ERROR_BUSY`)：返 `-1`、`initialized` 保持 `1`、清除故障后正常 `destroy` 返 `0`。
  6. `Cond TimedWait`：`ERROR_TIMEOUT` 映射 `TIMEOUT (1)` 且 `LastError == ERROR_SUCCESS`；`ERROR_GEN_FAILURE` 映射 `NATIVE (-2)` 且保留 `ERROR_GEN_FAILURE`。
  7. `Wait Slice`：`ERROR_GEN_FAILURE` 返 `-1`；`60001u` / `UINT32_MAX` 返 `-1` + `ERROR_INVALID_PARAMETER`；`0u` 返 `0` + `ERROR_SUCCESS`。
- 同步在 `test_clock_and_wait_slice()` 补齐 POSIX（无错误钩子 `0u` 清零、有错误钩子 `0u` 保留 `ENOSYS`、非零钩子清零、`clock_gettime` 注入 `EIO`）与 Windows（无错误钩子 `0u` 清零、有错误钩子 `0u` 保留 `ERROR_GEN_FAILURE`、非零钩子清零、`QPF` 注入 `ERROR_NOT_SUPPORTED`、`QPC` 注入 `ERROR_INVALID_FUNCTION`）断言。

---

## 4. 测试矩阵与实际结果

**本地实测环境（Linux）：** `gcc (GCC) 16.2.1 20260810`、`clang version 23.1.7`、`cmake version 4.5.2`、`ninja 1.13.2`、`-std=c11 -Wcast-qual -Werror`、`ARCX_DEPENDENCY_MODE=PORTABLE`。

| 平台 / 工具链 | 构建配置 | 证据来源 | CTest 结果 | 耗时 | 退出码 |
|---|---|---|---|---:|---:|
| Linux GCC 16.2.1 | Debug | **本地实测** | `13/13 PASS`（`P1_03_02_PlatformSync` `1.19 s`） | `1.22 s` | `0` |
| Linux GCC 16.2.1 | Release | **本地实测** | `13/13 PASS`（`P1_03_02_PlatformSync` `1.12 s`） | `1.15 s` | `0` |
| Linux Clang 23.1.7 | Debug | **本地实测** | `13/13 PASS`（`P1_03_02_PlatformSync` `1.09 s`） | `1.12 s` | `0` |
| Linux Clang 23.1.7 | Release | **本地实测** | `13/13 PASS`（`P1_03_02_PlatformSync` `1.12 s`） | `1.15 s` | `0` |
| Linux Clang 23.1.7 | Debug + `ASan+UBSan` (`detect_leaks=1:halt_on_error=1`) | **本地实测** | `13/13 PASS`（`P1_03_02_PlatformSync` `1.40 s`） | `1.67 s` | `0` |
| Linux Clang 23.1.7 | Debug + 零 suppression `TSan` (`halt_on_error=1:second_deadlock_stack=1`) | **本地实测** | `2/2 PASS`（`P1_02A_CrossThreadCancel` `0.03 s`、`P1_03_02_PlatformSync` `5.74 s`） | `5.78 s` | `0` |
| Linux Release | Release | **GitHub Actions Run #54 `51291339097`**（`650a44e`，任务上报摘要） | **`14/14 PASS`**（ELF `30/30`；`8/8 SUCCESS` 矩阵之一） | CI | `0` |
| Linux `ASan+UBSan` / `TSan` | Debug | **GitHub Actions Run #54 `51291339097`**（`650a44e`，任务上报摘要）+ 推送前本地 `TSan -R` | **`14/14 PASS`**（按 Run #54 摘要；另注 `650a44e` 推送前本地 `TSan -R` **`3/3 PASS`**） | CI | `0` |
| Windows MSVC x64 | **Debug** | **GitHub Actions Run #54 `51291339097`**（`650a44e`，任务上报摘要）；历史：Run #53 [`50793036119`](https://github.com/xiaokanchengyang/arcx/actions/runs/50793036119)（`6b1aa5e`） | **`14/14 PASS`**（PE `30/30`；`8/8 SUCCESS` 矩阵之一） | CI | `0` |
| Windows Clang x64 | **Debug** | **GitHub Actions Run #54 `51291339097`**（`650a44e`，任务上报摘要）；历史：Run #53 [`50793036119`](https://github.com/xiaokanchengyang/arcx/actions/runs/50793036119)（`6b1aa5e`） | **`14/14 PASS`**（PE `30/30`；`8/8 SUCCESS` 矩阵之一） | CI | `0` |
| Windows MSVC x64 | **Release** | **GitHub Actions Run #54 `51291339097`**（`650a44e`，任务上报摘要）；历史：Run [`50466684685`](https://github.com/xiaokanchengyang/arcx/actions/runs/50466684685)（`f01dcca`）、Run #52（`c0dcd97`）、Run #53 [`50793036119`](https://github.com/xiaokanchengyang/arcx/actions/runs/50793036119)（`6b1aa5e`） | **`14/14 PASS`**（PE `30/30`；`8/8 SUCCESS` 矩阵之一） | CI | `0` |
| Windows Clang x64 | **Release** | **GitHub Actions Run #54 `51291339097`**（`650a44e`，任务上报摘要）；历史：Run [`50466684685`](https://github.com/xiaokanchengyang/arcx/actions/runs/50466684685)（`f01dcca`）、Run #52（`c0dcd97`）、Run #53 [`50793036119`](https://github.com/xiaokanchengyang/arcx/actions/runs/50793036119)（`6b1aa5e`） | **`14/14 PASS`**（PE `30/30`；`8/8 SUCCESS` 矩阵之一） | CI | `0` |
| Manifest CI (`scripts/verify_manifest_integrity.py`) | — | **GitHub Actions Run #54 `51291339097`**（`650a44e`，任务上报摘要）；历史：Run #53 [`50793036119`](https://github.com/xiaokanchengyang/arcx/actions/runs/50793036119)（`6b1aa5e`） | **`PASS`**（`8/8 SUCCESS` 矩阵之一） | CI | `0` |
| Windows TSan | — | 不支持 | **`NOT_SUPPORTED / NOT_RUN`** | — | — |
| Windows ARM64 | `/std:c11 /volatile:iso` | 未执行 | **`NOT_RUN`** | — | — |
| macOS APFS / `.dylib` | `OPEN-03` | 延期 | **`DEFERRED / NOT_RUN`** | — | — |

> **证据类型严格区分：** 静态代码审查见 [`8.1_INDEPENDENT_REVIEW.md`](8.1_INDEPENDENT_REVIEW.md) 与 [`8.2_INDEPENDENT_REVIEW.md`](8.2_INDEPENDENT_REVIEW.md)（只读审查，未执行动态测试）；上表历史 Linux 本地 `13/13` 为 `8.1 R1`（`f01dcca`/`c0dcd97`）实测，**GitHub Actions Run #54（`51291339097`，`8/8 SUCCESS` @ `650a44e`）为 `8.2` 测试实际动态 CI 基线，最新 CI 为 Run #55（`51564313054`，`8/8 SUCCESS` @ `e118b39`；任务上报摘要，原始 CI 日志未存于本地仓库）**（历史 Run #53 `50793036119` 对应 `6b1aa5e`）。

### 导出符号与静态审计
- `libarcx.so` (GCC 16.2.1 / Clang 23.1.7 Release，本地历史实测及 Run #54 `51291339097` @ `650a44e`)：精确 **`30/30`**，`arcx_plat_*` / `_for_test` / `g_arcx_*` / `system` / `popen` 零泄漏。
- `arcx.dll` (Windows MSVC / Clang x64 Debug & Release，Run #54 `51291339097` @ `650a44e`；历史 Run #53 `50793036119` @ `6b1aa5e` / Release Run `50466684685` / Run #52)：精确 **`30/30`**。
- `include/`：`PUBLIC_INCLUDE_LEAK=NONE`（零 `pthread.h` / `windows.h` / `stdatomic.h` / `platform.h` / `ARCX_INTERNAL_TESTS` 泄漏）。
- `MANIFEST.md` / `SHA256SUMS.txt`：`scripts/verify_manifest_integrity.py` **PASS**（本地及 GitHub Actions Run #54 `51291339097` / 历史 Run #53 `50793036119` 动态 CI 校验全通过）。

---

## 5. 剩余未验证平台与并发风险评估

- **剩余未验证平台：** `Windows ARM64 = NOT_RUN`、`Windows TSan = NOT_SUPPORTED / NOT_RUN`、`macOS = DEFERRED / NOT_RUN`（Windows MSVC/Clang x64 Debug 与 Release 及 Manifest CI 均已在 GitHub Actions Run #54 `51291339097` [历史 Run #53 `50793036119`] 上 `PASS`）。
- **新增并发风险评估：**
  - **无新增生产代码并发风险：** 仅修改 `arcx_plat_monotonic_now_ns()` 的 TLS `errno` / `LastError` 清理顺序，以及 `#if defined(ARCX_INTERNAL_TESTS)` 隔离的时钟故障注入点；未触碰任何锁、原子状态机或 Round 7.3 Permit / `CLEANUP` 协议。
  - **CTest 死锁防护：** `P1_03_02_PlatformSync` 已配置 `TIMEOUT 60`（POSIX / Windows 均生效），超时即失败，不屏蔽错误。
  - **测试代码注意：** `wait_for_cond_waiters()` 依赖单调时钟与 `arcx_plat_thread_yield()`，不存在无界死循环，且在 `TSan` 下零竞争通过（`5.74 s`）。在 `test_windows_wrapper_faults()` 中，Windows 端 `#3 Mutex Unlock` 注入故障跳过了 `ReleaseSRWLockExclusive`，测试随后清除了故障钩子并立即执行正常 `unlock` 以释放锁，符合配对约束。

---

## 6. 8.1 独立审查提交材料清单与门禁结论

- **固定代码基线：** **最新 HEAD `e118b3906c63b726492d847d9df29a3bab567db5`（`e118b39`，最新 CI GitHub Actions Run #55 `51564313054` `8/8 SUCCESS`）；`8.2` 测试实际动态 CI 基线 `650a44ef5ba3d0c31148071439477aaf1d4feb94`（`650a44e`，GitHub Actions Run #54 `51291339097` `8/8 SUCCESS` — 任务上报 CI 摘要；原始 CI 日志未存于本地仓库）**；历史基线：报告基线 `f01dcca5228cfec9e9794c965fd36acd15bd8e78`（Run [`50466684685`](https://github.com/xiaokanchengyang/arcx/actions/runs/50466684685) `8/8 SUCCESS`）、收尾提交 `c0dcd97af8b80019d8f58f097c466ae5fdef5031`（GitHub Actions Run #52 `8/8 SUCCESS`）、审查提交 `6b1aa5eddd829cdf15d1768f3587871d98ae351a`（GitHub Actions Run #53 [`50793036119`](https://github.com/xiaokanchengyang/arcx/actions/runs/50793036119) `8/8 SUCCESS`）
- **8.1 源码与测试文件：** `src/libarcx/platform/platform.h`、`src/libarcx/platform/platform_posix.c`、`src/libarcx/platform/platform_win32.c`、`cmake/ArcxCompilerWarnings.cmake`、`tests/unit/test_platform_sync.c`、`CMakeLists.txt`、`scripts/verify_manifest_integrity.py`
- **不自行宣布 8.1 或 8.2 获外部最终批准（均 `PENDING EXTERNAL ACCEPTANCE`，非 `ACCEPTED`）**：独立审查发现项 `M-01` 与 `L-01`–`L-06` 已于 `63d357f` 修复合并并经 Run #54 `51291339097` 验证（`L-02`/`L-03`/`L-05` Win32 运行时由 `PENDING_CI` 更新为 `CI PASS (Run #54 51291339097)`，详见 [`8.1_INDEPENDENT_REVIEW.md`](8.1_INDEPENDENT_REVIEW.md)）；`8.2` `T-CTX-01`–`T-CTX-12` 测试套件已合并至 `650a44e` 并通过 Run #54，`8.2` 独立代码审查已完成（[`8.2_INDEPENDENT_REVIEW.md`](8.2_INDEPENDENT_REVIEW.md)，`0 Critical / 0 High`），`CTX-C1` 生产上层调用方集成 `NOT STARTED`；`T-SYNC-*` 全部保持 `PLANNED`；Coordinator `8.3`/`8.4`（仅就绪蓝图 + 内部头文件草案，零 `.c` 实现）与 Backend Manager C 均保持 `NOT STARTED`。
