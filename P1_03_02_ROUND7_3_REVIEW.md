# ARCX `P1-03-02` Round 7.3 独立终审报告与 Platform Sync 8.1 实施准备

> **内部审查声明：** 本报告汇总 4 个独立只读 Subagents（`Agent A` C11、`Agent B` POSIX、`Agent C` Windows、`Agent D` Tests）对固定提交 `0c3565f2c0d6b02b17b7c544ef4bf4084e21f55e` 的并行终审结论。**内部 Agent 预审不等于外部正式技术批准**；本轮结论仅授权进入 **`Platform Sync 8.1`**（低阶平台原语 `platform.h` / `platform_posix.c` / `platform_win32.c` + 内部单元测试），**不批准**启动 `8.2`、Coordinator `8.3`/`8.4`、公共 API 冻结或 Backend Manager 实现。

---

## 1. 基线与门禁状态

| 项目 | 值 |
|---|---|
| 仓库 | `xiaokanchengyang/arcx` |
| 分支 | `phase1-p1-03-02-prerequisites` |
| 上一报告基线 | `962155002b3151d56920be4c8e753d831fc54a79` (`P1_03_02_ROUND7_2_1_REVIEW.md`) |
| Round 7.3 被审提交（纯文档） | `0c3565f2c0d6b02b17b7c544ef4bf4084e21f55e` (`docs(p1-03-02): resolve F-02 waiter CLEANUP liveness via Scheme A (Round 7.3)`) |
| `ARCX_API_FROZEN` | `0` |
| 导出符号白名单 | 精确 `30/30`（本轮零修改） |
| `API APPROVAL` | `PENDING_APPROVAL` |
| `BACKEND MANAGER C` | `NOT STARTED` |
| 门禁判定 | **`APPROVED FOR PLATFORM SYNC 8.1`**（`0` P0，`0` 阻断 8.1 的 P1） |

---

## 2. F-02 并发活性问题：方案比较与 10 场景证明

### 2.1 方案比较（选定方案 A）

| 维度 | 方案 A（选定：`CLEANUP` Permit + 线程私有 `registered`） | 方案 B（拆出锁外 `_Atomic uint32_t zip_gate_waiters`） |
|---|---|---|
| 状态编码 `coord_ctrl` | 保持 3-bit `0..7`，零新位 | 虽无需新位，但引入额外原子同步域 |
| `zip_gate_busy` / `waiters` 一致性 | **单锁原子一致性保留** | 拆散单锁，`busy: 1->0` 判定 `waiters==0` 易发双字漏通知竞态 |
| 与 `FINALIZING` / `free(c)` 关系 | 复用现有 `CLEANUP` 许可 | 仍需 `CLEANUP` 许可，未简化生命周期 |
| 结论 | **采纳**（`P1_03_02_PLATFORM_SYNC_DESIGN.md` §5.2） | 驳回 |

### 2.2 10 场景验证摘要

1. **已登记未睡即取消/超时：** `registered = 1` 在首次 `unlock` 前即置位，`for (;;)` 首轮检查跳转 `cleanup_waiter:`，exactly-once 递减。
2. **锁外休眠期间：** 0 锁 0 许可；`wait_slice_ms != 0` 直接 `latch_poison(c)` 返 `ARCX_ERR_INTERNAL`（`EINTR` 返 `0`）。
3. **进入 `DRAINING`：** `begin_commit(0, &p)` 返 `ERR_DRAINING` 或 `lock_or_poison` 返 `ERR_NOT_ACTIVE` 均经 `cleanup_waiter:`。
4. **取消/超时/正常唤醒/Shutdown：** `cancel`/`deadline` 保留 `CANCELLED` / `RESOURCE_LIMIT`；`pred == true` 同临界区 `waiters--` + `zip_gate_busy = 1`（禁提前 `return`）；**`8.3-P1-1` 已修补：`ERR_BUSY_TIMEOUT` 在重试 `lock_or_poison` 后亦进入 `cleanup_waiter:`**。
5. **`CLEANUP` 许可获取：** `begin_commit(c, 1, &p)` 接受 `ACTIVE | DRAINING`，传 `opt_ctx = NULL`、`max_wait_ms = ARCX_COORD_LOCK_MAX_WAIT_MS (5000 ms)`，严守 `unlock -> if (became_zero) inc_seq(&drain_seq) -> end_commit`。
6. **`CLEANUP` 被拒：** 仅在 `POISONING`/`POISONED`/`QUARANTINED`/`FINALIZING`/`DESTROYED`/`UNINIT` 下被拒，返 `ARCX_ERR_INTERNAL`，0 新锁 0 `end_commit`，终态保留 `zip_gate_waiters`。
7. **多 Waiter 并发退出：** `zip_gate_mutex` 串行化，每线程私有 `registered` 精确 `1->0` 一次，最后归零者递增 `drain_seq`。
8. **Shutdown 与 Waiter 并发：** 全程非阻塞 `trylock` + 锁外切片休眠，零死锁；`waiters > 0` 期间 Shutdown 停 Step 2，归零后 `inc_seq(&drain_seq)` 严格发生于 `end_commit` 之前，`begin_finalize` 无法提前销毁。
9. **`QUARANTINED` 并发：** 未入临界区则 `lock_or_poison` 立即返 `ERR_QUARANTINED`（刚获锁则零写立即 `unlock`）；已入临界区则按 7.2 方案 A 完成有界递减与 `unlock -> inc_seq -> end_commit`。
10. **5000 ms 有界排空：** `opt_ctx = NULL` 防已取消 Context 自阻，单调时钟 (`QPC`/`CLOCK_MONOTONIC`) 判定真实超时，无无限等待。

---

## 3. 四路独立 Round 7.3 原始结论（保留全部异议与条件）

| Agent | Conversation ID | 角色 | 原始结论（Verbatim） | P0 | 阻断 8.1 的 P1 |
|---|---|---|---|---:|---:|
| **Agent A** | `0f4d0de2-cf1f-4d9f-a6a4-1a69a7cc44b8` | C11 / Coordinator Final Reviewer | **`VERDICT: APPROVED WITH CONDITIONS`** | 0 | 0 |
| **Agent B** | `c1e7abcc-bc28-4bbb-a49e-d820cb7e3909` | POSIX `pthread` / Mutex Final Reviewer | **`VERDICT: APPROVED FOR PLATFORM SYNC 8.1`** | 0 | 0 |
| **Agent C** | `5812a64c-da22-43c3-aa10-c6594b4c28f8` | Windows `SRWLOCK` / ARM64 Final Reviewer | **`VERDICT: APPROVED FOR PLATFORM SYNC 8.1`** | 0 | 0 |
| **Agent D** | `1f820660-771f-44b6-ac2b-69d535b9bcc6` | Adversarial Test Falsifiability Reviewer | **`VERDICT: APPROVED WITH CONDITIONS`** | 0 | 0 |

### 原始保留意见与处理状态

| 编号 | 来源 | 级别 | 发现摘要 | 归属阶段 | 当前状态 |
|---|---|---|---|---|---|
| **`8.3-P1-1`** | Agent A / B / C | P1（仅阻断 8.3，不阻断 8.1） | §5.2 `:550` 重试 `lock_or_poison` 漏接 `ARCX_COORD_LOCK_ERR_BUSY_TIMEOUT -> cleanup_waiter:`，健康锁超时可能泄漏 `zip_gate_waiters` 并导致 Shutdown 误进 `QUARANTINED` | Coordinator 8.3（本轮已补文档） | **DOC CLOSED**（已在 `P1_03_02_PLATFORM_SYNC_DESIGN.md` §5.2 修复） |
| **`8.3-P2-1`** | Agent A / B / C / D | P2 | §5.2 伪代码显式初始化 `int became_zero = 0;`、检查 `unlock() != 0`、`check_cancel_or_deadline` 时钟错误直接 `latch_poison`、注明 `pred == true` 无中断提前返回 | Coordinator 8.3（本轮已补文档） | **DOC CLOSED** |
| **`8.3-P2-2`** | Agent A | P2 | §4.4 Row 7 `zip_gate_waiters` 写路径补 `--(ACTIVE on pred==true / CLEANUP on cleanup_waiter)` | Coordinator 8.3（本轮已补文档） | **DOC CLOSED** |
| **`8.3-P2-3`** | Agent D | P2 | `P1_03_02_PREREQUISITE_TEST_PLAN.md:7` 补枚举 `BEFORE_WAITER_CLEANUP_COMMIT` 与 `REGISTERED_BEFORE_FIRST_SLEEP`；收紧 `13-SD-W1..W3`；修正 `T-SYNC-14` 分支 E 措辞；同步 `:3,5,52,55` 摘要 | Test Plan（本轮已补文档） | **DOC CLOSED** |
| **`8.1-P2-1`** | Agent B / C / D | P2 | `platform_posix.c:52,63,65,131-143`、`platform_win32.c:36,75-112`、`cmake/ArcxCompilerWarnings.cmake` (`-Wcast-qual`)、Win32 `_Alignas(8)` `InterlockedIncrement64` `debug_thread_uid` 辅助、`§4.2` `atomic uint64_t` -> `_Atomic uint64_t` | Platform Sync 8.1 | **SCHEDULED IN 8.1**（随本轮 8.1 提交闭环） |
| **`OPEN-03`** | Agent B / C / D | Deferred | macOS `_DARWIN_C_SOURCE` / `mach_wait_until` / `pthread_cond_timedwait_relative_np` 与 ARM64 实机运行验证 | 后续专项 | **DEFERRED**（未宣称 `PASS`） |

---

## 4. Platform Sync 8.1 实施计划（严格限定边界）

### 允许修改 / 新增
1. `cmake/ArcxCompilerWarnings.cmake`：GCC/Clang 添加 `-Wcast-qual`。
2. `src/libarcx/platform/platform.h`：隔离平台头文件（`_WIN32_WINNT >= 0x0601` / `<windows.h>` + `C5105` 兼容 pragma / `<stddef.h>` / `<string.h>` 或 `<pthread.h>`）、`ARCX_THREAD_LOCAL`、`arcx_plat_atomic_u32` + Win32 `memcpy` helpers + `_Static_assert`s、`load_seq`/`cas_seq`/`inc_seq`、`arcx_plat_current_thread_uid()`、`arcx_plat_mutex`/`arcx_plat_cond` 及 `ARCX_PLAT_INIT_*`/`trylock`/`wait`/`arcx_plat_sync_diag`/`thread_yield`/`wait_slice_ms` 与内部确定性故障注入钩子（`#if defined(ARCX_INTERNAL_TESTS)` 隔离，零导出）。
3. `src/libarcx/platform/platform_posix.c`：修复 `:52` (`-Wcast-qual`)、`:63/:65` (`seq_cst`)、`:131-143` (`EIO` 与 `errno=0`)；实现全部 POSIX 原语（严格直接 `rc` -> `errno = saved_rc`、Branches A–E、`clock_nanosleep` `rmtp=NULL` `EINTR->0`、`slice_ms==0` 直调 `sched_yield()`）。
4. `src/libarcx/platform/platform_win32.c`：修复 `:36` (`-Wcast-qual`)、`:75-112` (`SetLastError(0)` 与 `rem_ns <= 999999999ULL`)；实现全部 Win32 原语（`InitializeSRWLock` / `TryAcquireSRWLockExclusive` / `ReleaseSRWLockExclusive` 零 `memset`、`Interlocked*` + `memcpy`、`InterlockedIncrement64`、`Sleep` + `SetLastError(0)`、`SwitchToThread`、内部 mock 故障钩子明确标注非 OS 错误）。
5. `tests/unit/test_platform_sync.c` + 根 `CMakeLists.txt` 注册（复用 `ARCX_STATIC` 内部白盒模式，零 `.so`/`.dll` 导出影响）。

### 严格禁止
- 禁止创建或修改 `include/arcx/`（含 `capability.h`）、`src/libarcx/libarcx.map`、`PE` 导出白名单、`src/libarcx/core/`。
- 禁止启动 `8.2`、Coordinator `8.3`/`8.4`、Backend Manager。
- 禁止把未执行的 Windows/ARM64/macOS 测试标为 `PASS`。
