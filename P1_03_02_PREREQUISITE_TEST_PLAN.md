# ARCX `P1-03-02` 前置测试计划：Context 时间边界与跨平台同步原语

- **状态：** `PROPOSED_FOR_PREREQUISITE_REVIEW`（**本表全部新增前置测试用例 `T-CTX-01`–`T-CTX-12` 与 `T-SYNC-01`–`T-SYNC-12` 当前均未编码运行，执行状态统一为 `PLANNED`，严禁标 `PASS`**）
- **编号隔离声明（§5.5 强制要求）：** 本计划采用独立前缀 **`T-CTX-*`** 与 **`T-SYNC-*`**，绝不覆盖、复用或重排 [`TEST_MATRIX.md`](tests/phase1/p1_03_design/TEST_MATRIX.md) 中已规划的 `T-BM-01`–`T-BM-15`（含 `T-BM-14A/B/C`，亦保持 **`PLANNED`**）。
- **测试钩子红线：** 所有异常注入钩子（单调时钟故障/时间推进钩子、OS init/mutex/cond 失败注入钩子）仅允许放在内部头文件 [`src/libarcx/platform/platform.h`](src/libarcx/platform/platform.h)，**严禁暴露入 `include/arcx/` 公共头文件或 `libarcx.map` / PE 导出白名单（维持 30/30）**。

---

## 1. Context 既有用例实态 vs 前置新增边界（`T-CTX-01`–`T-CTX-12`）

**历史基线说明：** 现有 `P1-02A` 三项 CTest（[`test_context_cancel.c`](tests/unit/test_context_cancel.c)、[`test_tsan_cancel.c`](tests/unit/test_tsan_cancel.c)、[`test_clock_fault.c`](tests/unit/test_clock_fault.c)）已验证基础路径，但尚缺毫秒边界 `-1 ns`、Cancel 与 Deadline 并存优先级、`UINT64_MAX` 超时边界、`max_elapsed_ms > 0` 禁用/边界细节与内部 `clear_seq` 内存序强化验证。下列扩展与复核矩阵当前均为 **`PLANNED`**：

| 测试 ID | 状态 | 覆盖项（§5.1） | 初始状态 & 注入/操作方式 | 预期返回码、错误分类 & 断言 |
|---|---|---|---|---|
| **`T-CTX-01`** | **`PLANNED`** | Cancel 已触发时 Checkpoint | `request_cancel(ctx)` 置位；测 `start_ns=0` 与 `start_ns>0` | `ARCX_STATUS_CANCELLED`，`arcx_error_get_category == ARCX_ERR_CANCELLED` (`-11`) |
| **`T-CTX-02`** | **`PLANNED`** | Cancel 未触发正常返回 | `cancel_flag == 0`，`max_elapsed_ms == 0` 或未到期 | `ARCX_STATUS_OK`，`*out_err == NULL` |
| **`T-CTX-03`** | **`PLANNED`** | Deadline 未到达边界（`max_elapsed_ms * 1e6 - 1` ns） | 时钟钩子设 `now_ns = start_ns + 4999999999ULL`（`max_elapsed_ms=5000`） | 整除得 `4999 < 5000`，必须返回 `ARCX_STATUS_OK`，`*out_err == NULL` |
| **`T-CTX-04`** | **`PLANNED`** | Deadline 恰好到达（`== max_elapsed_ms * 1e6` ns） | 时钟钩子设 `now_ns = start_ns + 5000000000ULL`（`max_elapsed_ms=5000`） | 返 `ARCX_STATUS_ERROR`，`ARCX_ERR_RESOURCE_LIMIT` (`-7`) |
| **`T-CTX-05`** | **`PLANNED`** | Deadline 已超时（`+1 ns` 与 `+60 s`） | 时钟钩子设超过阈值 | 返 `ARCX_STATUS_ERROR`，`ARCX_ERR_RESOURCE_LIMIT` (`-7`) |
| **`T-CTX-06`** | **`PLANNED`** | Deadline 禁用场景矩阵 | 1) `max_elapsed_ms == 0` + 巨大 `start_ns` 与 elapsed；2) `max_elapsed_ms > 0` + `start_ns == 0` | 均跳过 deadline 检查返 `ARCX_STATUS_OK`；同时测试内部守卫验证 `max_elapsed_ms > 0` 下调用方不得传入 `start_ns == 0`（`CTX-C1`） |
| **`T-CTX-07`** | **`PLANNED`** | 单调时钟读取失败 | 时钟钩子返回 `0u`（以及 `global_init` 期故障后恢复） | fail-closed 返 `ARCX_STATUS_ERROR` + `ARCX_ERR_INTERNAL` (`-13`)，随后正常可恢复 |
| **`T-CTX-08`** | **`PLANNED`** | 时钟异常值（`now_ns < start_ns`、`0 -> 1` 避让、极值 `UINT64_MAX`） | 时钟钩子返回 `start_ns - 1`、`1`、`UINT64_MAX` | `now_ns < start_ns` 返 `ARCX_ERR_INTERNAL` (`-14`)，零无符号下溢绕回 |
| **`T-CTX-09`** | **`PLANNED`** | 时间单位转换与无溢出极值边界 | 设 `max_elapsed_ms = 1u` 测 `999,999 ns` vs `1,000,000 ns`；设 `max_elapsed_ms = UINT64_MAX` | 无乘法溢出、`999,999 ns` 为 `OK`、`1,000,000 ns` 为 `RESOURCE_LIMIT` |
| **`T-CTX-10`** | **`PLANNED`** | Cancel 与 Deadline **同时满足**优先级 | 同时置 `cancel_flag = 1` 且设 `now_ns >= deadline`（及 `now_ns == 0`） | 严格返回 **`ARCX_STATUS_CANCELLED` (`ARCX_ERR_CANCELLED`, `-11`)**，不被 `RESOURCE_LIMIT` 或 `INTERNAL` 覆盖 |
| **`T-CTX-11`** | **`PLANNED`** | `reset_cancel` 合法生命周期 | 仅在 `join` 全部外部取消线程后调用 `arcx_context_reset_cancel(ctx, &err)` | 返回 `ARCX_STATUS_OK`，`is_cancelled == 0`，随后可再次正常触发取消与检查点 |
| **`T-CTX-12`** | **`PLANNED`** | 跨线程取消与 Owner 销毁/TSan 同步 | `4+` 轮受 mutex+condvar 同步重叠压力（worker 轮询 + 1,000 次 `request_cancel`，严格先 `join` 再 `reset`/`destroy`） | 零竞争告警（Linux Clang 零 suppression TSan `exit=0`）、Windows 多轮压测退出 `0` |

---

## 2. 跨平台 Mutex 与 Condition Variable 测试矩阵（`T-SYNC-01`–`T-SYNC-12`）

| 测试 ID | 状态 | 覆盖项（§5.2–§5.4） | 测试方法与故障/注入条件 | 预期行为、返回值 & 清理断言 |
|---|---|---|---|---|
| **`T-SYNC-01`** | **`PLANNED`** | Mutex 基本初始化/销毁/NULL 边界 & 失败清理 | 正常 `init`/`lock`/`unlock`/`destroy`；传入 `NULL`；POSIX 测试钩子注入 `pthread_mutexattr_settype` / `pthread_mutex_init` 失败 | 成功返 `0`；无效入参/注入失败返 `-1` 且 `initialized == 0`，无未释放属性对象，ASan/LSan 0 泄漏 |
| **`T-SYNC-02`** | **`PLANNED`** | Mutex 多线程互斥与长期压力无死锁 | 8 线程对共享非原子结构体（含校验和计数）各加锁更新 `50,000` 次 | 最终校验和严格等于 `400,000`，TSan `0` 数据竞争，`0` 死锁（Watchdog 限内完结） |
| **`T-SYNC-03`** | **`PLANNED`** | Mutex 配对校验与非法生命周期检查 | 检查 `unlock` 前持有校验、重复 `destroy` 与未 `init` 直接 `lock`/`unlock`/`destroy` 返回值 | 非初始化/重复销毁保护分支确定返回 `-1`（不崩溃），所有正当路径严格成对释放 |
| **`T-SYNC-04`** | **`PLANNED`** | CondVar `signal` 单唤醒与 `broadcast` 全唤醒 | `signal` 唤醒 1 个等待者逐次递减工作量；`broadcast` 一次性唤醒 8 个等待 `predicate` 线程 | 全部等待者按预期退出阻塞，无永久挂起，退出后等待者计数归 `0` |
| **`T-SYNC-05`** | **`PLANNED`** | Timed Wait 正常超时 & `0 ms` / 大上限边界 | 无信号下调用 `timedwait_ms(..., 20)`；测试 `timeout_ms = 0` 与 `timeout_ms = UINT32_MAX` 防 `INFINITE` 钳制 | `20 ms` 返回 `ARCX_PLAT_WAIT_TIMEOUT (1)` 且锁仍持有；`0 ms` 立即返 `TIMEOUT`；`UINT32_MAX` 绝不永挂（或拒绝/钳制），调用方单调时间测量确认超时不提前触发 |
| **`T-SYNC-06`** | **`PLANNED`** | Timed Wait 超时前被唤醒 & 唤醒/超时竞争 | 线程 A wait `500 ms`，线程 B 在 `<= 50 ms`（通过状态通知）设 predicate 并 `signal`；另有高压随机 `0–5 ms` 信号 vs 超时竞争 | 早期唤醒返 `SIGNALED`；竞争下无论返回 `SIGNALED` 还是 `TIMEOUT`，**调用方 while(predicate) 均能准确捕获已就绪状态零丢信** |
| **`T-SYNC-07`** | **`PLANNED`** | Spurious Wakeup 抗性与无等待者空发 Signal/Broadcast | 向已就绪或尚不满足 `predicate` 状态多发额外 `signal`/`broadcast` 验证 `while (!pred)`；无等待线程时调 `signal`/`broadcast` | `while` 循环免疫伪唤醒，无提前退出或损坏共享状态；空等待者调用安全返回 `0` |
| **`T-SYNC-08`** | **`PLANNED`** | 多等待者安全退出、多轮 Init/Destroy 与清理守卫 | 8 个等待者退出并在持锁检查 `active_waiters == 0` 后调用 `cond_destroy`/`mutex_destroy`，循环 100 轮 | 每轮均无 `EBUSY` 销毁失败或悬空唤醒，LSan `0` 泄漏 |
| **`T-SYNC-09`** | **`PLANNED`** | Timed Wait 系统错误处理（禁误判 Timeout） | 通过测试钩子 / 非法未初始化 cond 触发 OS wait 故障（非 `ETIMEDOUT` / 非 `ERROR_TIMEOUT`） | 严格返回 `ARCX_PLAT_WAIT_ERROR (-1)`，**绝不返回 `ARCX_PLAT_WAIT_TIMEOUT`** |
| **`T-SYNC-10`** | **`PLANNED`** | 有限时间片 Cancel + Deadline 复合等待延迟 | 模仿 Single-Flight / BudgetPool：线程 B 调 `timedwait_ms(slice=5ms)` 循环重检 `arcx_context_check_checkpoint()`，控制线程分别投递 `request_cancel(ctx)` 与过期 `max_elapsed_ms` | 取消路径返 `ARCX_STATUS_CANCELLED`、超时路径返 `ARCX_STATUS_ERROR (ARCX_ERR_RESOURCE_LIMIT)`；Linux 与 Windows 实测取消响应稳定收敛（记录两端各自实测延迟分布，不掩盖 Windows ~15.6 ms timer 粒度） |
| **`T-SYNC-11`** | **`PLANNED`** | **Watchdog 死锁监控 & Sanitizer 全通道** | 以 `SIGALRM`/外部监控线程限 `10s` Watchdog 运行并发 Mutex/CondVar 压测 | Linux GCC/Clang（Release/Debug + ASan+UBSan + **零 suppression TSan**）、Windows MSVC/Clang（Release/Debug，**明确标注 TSan 在 Windows 不可用/未运行**）全数退出 `0` |
| **`T-SYNC-12`** | **`PLANNED`** | **公共 ABI 与符号零污染回归审计** | 执行完 sync 抽象扩展后审计 `include/arcx/`、`libarcx.map`、`nm`/`llvm-readobj` | `ARCX_API_FROZEN == 0`，导出符号精确维持 **30/30**，`include/arcx/` 零 OS/sync 类型泄漏 |

---

## 3. 跨平台测试证据记录与真实报告规范（§5.4 & §5.5）

所有后续执行结果**必须**按照以下字段留存原始日志并上报，不得以 Linux 结果替代 Windows 声明：
1. **环境元数据：** OS 版本（如 Arch Linux x86_64 / Ubuntu GitHub Runner / Windows 11 x64）、编译器与版本（GCC / LLVM Clang 23.1.7 / MSVC cl）、`CMAKE_BUILD_TYPE`（Debug/Release）及构建模式（`PORTABLE`/`SYSTEM`）。
2. **明确命令与原始输出：** 完整记录 `cmake` 配置命令、`ctest --output-on-failure` 全量输出与独立并发/Sanitizer 原生退出码。
3. **TSan 与未运行平台强约束：**
   - Linux Clang 若支持并执行 `ARCX_SANITIZER=TSAN`，**必须零 `TSAN_OPTIONS` suppression 且 `exit=0`**；
   - Windows MSVC / Windows Clang 若未使用 TSan，**必须明确标注 `TSAN=NOT_SUPPORTED / NOT_RUN`**（严禁标注 `PASS`）；
   - 本文件当前全部 `T-CTX-*` 与 `T-SYNC-*` 用例**均未编写新测试源码执行**，全部保留 **`PLANNED`**。
