# ARCX `P1-03-02` 前置测试计划：Context 时间边界与跨平台同步原语（二次修订版）

- **状态：** `PROPOSED_FOR_PREREQUISITE_REVIEW`（**本表全部新增前置测试用例 `T-CTX-01`–`T-CTX-12` 与 `T-SYNC-01`–`T-SYNC-12` 当前均未编码运行，执行状态统一为 `PLANNED`，严禁标 `PASS`**）
- **目标分支：** `phase1-p1-03-02-prerequisites`（修订基线：`85a4a2975c59e2d8fbc046b5a811c517d7ddb770`）
- **编号隔离声明：** 采用独立前缀 **`T-CTX-*`** 与 **`T-SYNC-*`**，绝不覆盖、复用或重排 [`TEST_MATRIX.md`](tests/phase1/p1_03_design/TEST_MATRIX.md) 中 `T-BM-01`–`T-BM-15`（含 `T-BM-14A/B/C`，全保持 **`PLANNED`**）。
- **测试钩子红线：** 所有异常注入钩子（单调时钟故障/推进、`pthread_*` / `SleepConditionVariableSRW` 系统调用故障注入）严格位于内部头文件 [`src/libarcx/platform/platform.h`](src/libarcx/platform/platform.h)，**严禁暴露入 `include/arcx/` 或 `libarcx.map` / PE 导出表（30/30）**。

---

## 1. Context 既有用例实态 vs 前置新增边界（`T-CTX-01`–`T-CTX-12`）

**历史基线说明：** 现有 `P1-02A` 三项 CTest（[`test_context_cancel.c`](tests/unit/test_context_cancel.c)、[`test_tsan_cancel.c`](tests/unit/test_tsan_cancel.c)、[`test_clock_fault.c`](tests/unit/test_clock_fault.c)）已验证基础路径，但尚缺毫秒边界 `-1 ns`、Cancel 与 Deadline 并存、`UINT64_MAX`、`CTX-C1` 不透明读取与 `clear_seq` 语义对齐测试。下列用例全部处于 **`PLANNED`**：

| 测试 ID | 状态 | 覆盖项 | 初始状态 & 注入/操作方式 | 预期返回码、错误分类 & 断言 |
|---|---|---|---|---|
| **`T-CTX-01`** | **`PLANNED`** | Cancel 已触发时 Checkpoint | `request_cancel(ctx)` 置位；测 `start_ns=0` 与 `start_ns>0` | `ARCX_STATUS_CANCELLED`，`arcx_error_get_category == ARCX_ERR_CANCELLED` (`-11`) |
| **`T-CTX-02`** | **`PLANNED`** | Cancel 未触发正常返回 | `cancel_flag == 0`，`max_elapsed_ms == 0` 或未到期 | `ARCX_STATUS_OK`，`*out_err == NULL` |
| **`T-CTX-03`** | **`PLANNED`** | Deadline 未到达边界（`max_elapsed_ms * 1e6 - 1` ns） | 时钟钩子设 `now_ns = start_ns + 4999999999ULL`（`max_elapsed_ms=5000`） | 整除得 `4999 < 5000`，必须返回 `ARCX_STATUS_OK`，`*out_err == NULL` |
| **`T-CTX-04`** | **`PLANNED`** | Deadline 恰好到达（`== max_elapsed_ms * 1e6` ns） | 时钟钩子设 `now_ns = start_ns + 5000000000ULL`（`max_elapsed_ms=5000`） | 返 `ARCX_STATUS_ERROR`，`ARCX_ERR_RESOURCE_LIMIT` (`-7`) |
| **`T-CTX-05`** | **`PLANNED`** | Deadline 已超时（`+1 ns` 与 `+60 s`） | 时钟钩子设超过阈值 | 返 `ARCX_STATUS_ERROR`，`ARCX_ERR_RESOURCE_LIMIT` (`-7`) |
| **`T-CTX-06`** | **`PLANNED`** | Deadline 禁用场景 & `CTX-C1` 不透明读极限守卫 | 1) 传 `start_ns==0` 与 `max_elapsed_ms==0` 核 `check_checkpoint`；2) **验证上层通过 `arcx_context_get_limits(ctx, &lim, &err)` 读得 `lim.max_elapsed_ms > 0` 后，当 `monotonic_now_ns() == 0` 时直接 fail-closed 返 `ARCX_ERR_INTERNAL`** | `check_checkpoint` 对 `start_ns==0`/`max_elapsed_ms==0` 跳过超时返 `OK`；上层守卫在 `lim.max_elapsed_ms > 0 && start_ns == 0` 时绝不静默跳过并返 `ARCX_ERR_INTERNAL` |
| **`T-CTX-07`** | **`PLANNED`** | 单调时钟读取失败 | 预先故意在 TLS 写入无关脏 `errno = EPERM` / `SetLastError(5)` 后注入时钟钩子返 `0u` | fail-closed 返 `ARCX_STATUS_ERROR` + `ARCX_ERR_INTERNAL` (`-13`)，且不泄漏先验无关 OS 错误码（`errno==0` 或真实失败 `errno`） |
| **`T-CTX-08`** | **`PLANNED`** | 时钟异常值（`now_ns < start_ns`、`0 -> 1` 避让、极值 `UINT64_MAX`） | 时钟钩子返回 `start_ns - 1`、`1`、`UINT64_MAX` | `now_ns < start_ns` 返 `ARCX_ERR_INTERNAL` (`-14`)，零无符号下溢绕回 |
| **`T-CTX-09`** | **`PLANNED`** | 时间单位转换与无溢出极值边界 | 设 `max_elapsed_ms = 1u` 测 `999,999 ns` vs `1,000,000 ns`；设 `max_elapsed_ms = UINT64_MAX` | 无乘法溢出、`999,999 ns` 为 `OK`、`1,000,000 ns` 为 `RESOURCE_LIMIT` |
| **`T-CTX-10`** | **`PLANNED`** | Cancel 与 Deadline **同时满足**优先级 | 同时置 `cancel_flag = 1` 且设 `now_ns >= deadline`（及 `now_ns == 0`） | 严格返回 **`ARCX_STATUS_CANCELLED` (`ARCX_ERR_CANCELLED`, `-11`)**，不被 `RESOURCE_LIMIT` 或 `INTERNAL` 覆盖 |
| **`T-CTX-11`** | **`PLANNED`** | `reset_cancel` 合法生命周期与 `clear_seq` 内存序 | 在外部线程 join 后调用 `arcx_context_reset_cancel(ctx, &err)`，同时验证 POSIX `clear_seq` 使用 `memory_order_seq_cst` | 返回 `ARCX_STATUS_OK`，`is_cancelled == 0`，可反复触发取消与检查点 |
| **`T-CTX-12`** | **`PLANNED`** | 跨线程取消与 Owner 销毁/TSan 同步 | `4+` 轮受内部同步原语协调并发压力（worker 轮询 + 1,000 次 `request_cancel`，严格先 `join` 再 `reset`/`destroy`） | 零竞争告警（Linux Clang 零 suppression TSan `exit=0`）、Windows 多轮压测退出 `0` |

---

## 2. 跨平台 Mutex 与 Condition Variable 测试矩阵（`T-SYNC-01`–`T-SYNC-12`，二次修订）

| 测试 ID | 状态 | 覆盖项 | 测试方法与故障/注入条件 | 预期行为、返回值 & 清理断言 |
|---|---|---|---|---|
| **`T-SYNC-01`** | **`PLANNED`** | Init 成功标志、逐步回滚与真实 POSIX `errno` 传递 | 正常 `init`/`destroy`；先置 TLS 脏 `errno = EAGAIN` 后注入 `pthread_mutexattr_settype` / `pthread_mutex_init` / `pthread_condattr_setclock(CLOCK_MONOTONIC)` / `pthread_cond_init` 返特定 error（如 `ENOMEM`/`ENOTSUP`） | 成功仅在完成后置 `initialized == 1` 返 `0`；注入失败逐步释放已建 `attr`、保持 **`initialized == 0`** 返 `-1`，且 **`errno` 精确等于注入 error（绝无 `EAGAIN` 过期污染、`CLOCK_MONOTONIC` 失败绝不回退 `CLOCK_REALTIME`）**；ASan/LSan 0 泄漏 |
| **`T-SYNC-02`** | **`PLANNED`** | Mutex 多线程互斥与长期压力无死锁 | 8 线程严格遵守 Lock/Unlock 配对规则，对共享非原子结构体各加锁更新 `50,000` 次 | 最终校验和严格等于 `400,000`，TSan `0` 数据竞争，`0` 死锁（Watchdog 限内完结） |
| **`T-SYNC-03`** | **`PLANNED`** | Mutex 生命周期边界与销毁失败保活（**修订版，§2 & §3**） | 1) 传 `NULL` / `!initialized` 给 `init`/`destroy`/`lock`/`unlock`；2) 合法 `destroy` 后再重复 `destroy` / `lock` / `unlock`；3) POSIX 测试注入 `pthread_mutex_destroy` 返回 `EBUSY`；**明确不对 Release 普通非递归锁执行未持有 `unlock()` 并要求返回 `-1`**（另附独立 `ARCX_DEBUG_SYNC` 诊断分支方案说明，不混入默认 Release） | 参数校验拦截返回 `-1`（`errno = EINVAL` / `ERROR_INVALID_PARAMETER`）；重复 `destroy` 返 `-1`；`EBUSY` 销毁失败返 `-1`、`errno == EBUSY` **且对象 `initialized` 严格保持为 `1`（不破坏活对象状态）** |
| **`T-SYNC-04`** | **`PLANNED`** | CondVar `signal` 单唤醒与 `broadcast` 全唤醒 | `signal` 唤醒 1 个等待者逐次递减工作量；`broadcast` 一次性唤醒 8 个等待 `predicate` 线程 | 全部等待者退出阻塞，无挂起，退出后等待者计数归 `0` |
| **`T-SYNC-05`** | **`PLANNED`** | Timed Wait 固定边界（`0` / `20` / `60000` / **`>60000` & `UINT32_MAX` 严格拒绝**，§4） | 无信号下测 `timeout_ms = 0`, `20`, `60000`；负向边界传 `timeout_ms = 60001u` 与 **`UINT32_MAX`** | `[0..60000]` 分别按约返回 `ARCX_PLAT_WAIT_TIMEOUT (1)` 且锁仍持有（`0 ms` 立即超时）；**`60001u` 与 `UINT32_MAX` 绝不进入 OS wait / 绝不传 `INFINITE`，直接返 `ARCX_PLAT_WAIT_ERROR (-1)`（`EINVAL`/`ERROR_INVALID_PARAMETER`）且进入前互斥锁保持持有未释放** |
| **`T-SYNC-06`** | **`PLANNED`** | Timed Wait 超时前被唤醒 & 唤醒/超时竞争 | 线程 A wait `500 ms`，线程 B 设 predicate 并 `signal`；另有高压随机 `0–5 ms` 信号 vs 超时竞争 | 早期唤醒返 `SIGNALED (0)`；竞争下无论 `SIGNALED` 还是 `TIMEOUT`，**调用方锁内重检 `while (!pred)` 均捕获就绪零丢信且确保锁已重获** |
| **`T-SYNC-07`** | **`PLANNED`** | Spurious Wakeup 抗性与无等待者空发 Signal/Broadcast | 向已就绪或未就绪状态发额外 `signal`/`broadcast` 验证 `while (!pred)`；无等待线程时调 `signal`/`broadcast`（及 `!c->initialized` 防护） | `while` 循环免疫伪唤醒；空等待者安全返回 `0`；未初始化 `cond` 调 `signal`/`broadcast` 返 `-1`（`EINVAL`/`ERROR_INVALID_PARAMETER`） |
| **`T-SYNC-08`** | **`PLANNED`** | 多等待者零等待销毁守卫、`EBUSY` 保留与多轮 Init/Destroy | 1) 8 等待者退出并持锁确认 `active_waiters == 0` 后解锁再 `cond_destroy`/`mutex_destroy`（循环 100 轮）；2) 注入 `pthread_cond_destroy` 返 `EBUSY` | 正常 100 轮 0 `EBUSY`、0 泄漏；`EBUSY` 失败返 `-1` (`errno == EBUSY`) 且 **`c->initialized` 严格保持 `1`** |
| **`T-SYNC-09`** | **`PLANNED`** | **Timed Wait 内部系统调用故障注入（修订版，§5：严禁使用未初始化原生 Cond）** | 1) **前置校验对照：** `!c->initialized` 传给 `timedwait_ms` 由封装层预先拦返 `-1`（绝不进入原生 OS 函数）；<br>2) **时钟故障注入：** 有效已持锁 `cond+mutex` 下注入 `clock_gettime` 返 `-1` (`EIO`)；<br>3) **原生 wait 系统错误注入：** 通过 `platform_posix.c` / `platform_win32.c` 内部测试钩子，在进入原生 wait 后分别注入 POSIX 返 `EINVAL` / `EPERM`（非 `ETIMEDOUT`）与 Win32 `SleepConditionVariableSRW` 返 `FALSE` + `ERROR_INVALID_FUNCTION`（非 `ERROR_TIMEOUT`） | 全路径严格返回 **`ARCX_PLAT_WAIT_ERROR (-1)`，绝不误判 `TIMEOUT`**，且捕获准确 OS 错误码（零过期错误）；场景 1/2 **锁保持持有**可安全 `unlock`；场景 3 记录底层异常不继续循环且触发 fail-closed 清理（**不假定任意底层错误皆跨平台一致持锁**） |
| **`T-SYNC-10`** | **`PLANNED`** | **有限切片 Cancel + Deadline 复合等待与实测延迟分布（修订版，§8）** | 使用推荐切片 `ARCX_SYNC_CANCEL_SLICE_MS = 5u` + `arcx_context_get_limits()` + `check_checkpoint()` 跑 1,000 次取消与超时等待，记录操作系统/CPU/timer 粒度 | 取消返回 `ARCX_STATUS_CANCELLED`、deadline 过期返回 `ARCX_ERR_RESOURCE_LIMIT`；**记录并输出 POSIX 与 Windows 实测响应延迟分布（min / p50 / p95 / max），诚实反映 Windows ~15.6 ms timer 调度事实，绝不以 `<= 30 ms` 作为无条件实时保证** |
| **`T-SYNC-11`** | **`PLANNED`** | **Watchdog 死锁监控 & Sanitizer 全通道** | 以 `10s` Watchdog 跑并发 Mutex/CondVar 压测 | Linux GCC/Clang（Debug/Release + ASan+UBSan + **零 suppression TSan**）、Windows MSVC/Clang（Debug/Release，**明确标注 `TSAN=NOT_SUPPORTED / NOT_RUN`**）退出 `0` |
| **`T-SYNC-12`** | **`PLANNED`** | **原生存储布局、严格别名与公共 ABI 零污染** | `_Static_assert` 验证 `platform.h` 原生 `SRWLOCK` / `CONDITION_VARIABLE` 存储与零 `void *opaque_ptr` 强转；审计 `include/arcx/`、`libarcx.map`、`nm`/`llvm-readobj` | `ARCX_API_FROZEN == 0`，精确维持 **30/30** 导出符号，`include/arcx/` 零 OS/sync 类型泄漏，-Wstrict-aliasing 零警告 |

---

## 3. 跨平台测试证据记录与真实报告规范

后续经批准执行时，必须完整记录并上报：OS/版本、编译器/版本、构建类型、`cmake`/`ctest` 原始命令、Windows/POSIX 实测取消延迟分布统计表、**Windows TSan 明确标为 `NOT_SUPPORTED / NOT_RUN`**。当前本表全部 `T-CTX-*` 与 `T-SYNC-*` 用例**尚未执行，全部保持 `PLANNED`**。
