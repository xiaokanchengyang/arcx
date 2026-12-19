# ARCX `P1-03-02` 前置测试计划：Context 时间边界与跨平台同步原语（第七轮终审修订版）

- **状态：** `PROPOSED_FOR_PREREQUISITE_REVIEW`（**本表全部新增前置测试用例 `T-CTX-01`–`T-CTX-12` 与 `T-SYNC-01`–`T-SYNC-14` [含 `T-SYNC-13 A–I`、`13J` 9 子项及新增场景 `J`–`O`] 当前均未编码运行，执行状态统一为 `PLANNED`，严禁标 `PASS`**）
- **目标分支：** `phase1-p1-03-02-prerequisites`（第七轮基于 `1c9bf13e8a6e4d59394115da744633b06caf5af8`，汇总 `Agent A/B/C/D` 全部 **`REJECTED`** 意见修订；严禁将旧 CI `8/8 PASS` 当作本轮新同步协议验证证据）
- **编号隔离声明：** 采用独立前缀 **`T-CTX-*`** 与 **`T-SYNC-*`**，绝不覆盖、复用或重排 [`TEST_MATRIX.md`](tests/phase1/p1_03_design/TEST_MATRIX.md) 中 `T-BM-01`–`T-BM-15`（含 `T-BM-14A/B/C`，全保持 **`PLANNED`**）；新增 Shutdown 场景 **`J`–`O`** 与 Permit 子项 **`13J-1..9`** 均使用独立子编号，不覆盖 `A–I`。
- **测试钩子与禁令红线：** 所有确定性调度与异常注入钩子（单调时钟、系统调用故障、`trylock`/调度暂停点，严禁使用 `pthread_barrier_t`）严格位于内部头文件 [`src/libarcx/platform/platform.h`](src/libarcx/platform/platform.h)，**严禁暴露入 `include/arcx/` 或 `libarcx.map` / PE 导出表（30/30）**。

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
| **`T-CTX-06`** | **`PLANNED`** | Deadline 禁用场景 & `CTX-C1` 不透明读极限守卫 | 1) 传 `start_ns==0` 与 `max_elapsed_ms==0` 核 `check_checkpoint`；2) 验证上层通过 `arcx_context_get_limits(ctx, &lim, &err)` 读得 `lim.max_elapsed_ms > 0` 后，当 `monotonic_now_ns() == 0` 时直接 fail-closed 返 `ARCX_ERR_INTERNAL` | `check_checkpoint` 对 `start_ns==0`/`max_elapsed_ms==0` 跳过超时返 `OK`；上层守卫在 `lim.max_elapsed_ms > 0 && start_ns == 0` 时绝不静默跳过并返 `ARCX_ERR_INTERNAL` |
| **`T-CTX-07`** | **`PLANNED`** | 单调时钟读取失败 | 预先故意在 TLS 写入无关脏 `errno = EPERM` / `SetLastError(5)` 后注入时钟钩子返 `0u` | fail-closed 返 `ARCX_STATUS_ERROR` + `ARCX_ERR_INTERNAL` (`-13`)，且不泄漏先验无关 OS 错误码 |
| **`T-CTX-08`** | **`PLANNED`** | 时钟异常值（`now_ns < start_ns`、`0 -> 1` 避让、极值 `UINT64_MAX`） | 时钟钩子返回 `start_ns - 1`、`1`、`UINT64_MAX` | `now_ns < start_ns` 返 `ARCX_ERR_INTERNAL` (`-14`)，零无符号下溢绕回 |
| **`T-CTX-09`** | **`PLANNED`** | 时间单位转换与无溢出极值边界 | 设 `max_elapsed_ms = 1u` 测 `999,999 ns` vs `1,000,000 ns`；设 `max_elapsed_ms = UINT64_MAX` | 无乘法溢出、`999,999 ns` 为 `OK`、`1,000,000 ns` 为 `RESOURCE_LIMIT` |
| **`T-CTX-10`** | **`PLANNED`** | Cancel 与 Deadline **同时满足**优先级 | 同时置 `cancel_flag = 1` 且设 `now_ns >= deadline`（及 `now_ns == 0`） | 严格返回 **`ARCX_STATUS_CANCELLED` (`ARCX_ERR_CANCELLED`, `-11`)**，不被 `RESOURCE_LIMIT` 或 `INTERNAL` 覆盖 |
| **`T-CTX-11`** | **`PLANNED`** | `reset_cancel` 合法生命周期与 `clear_seq` 内存序 | 在外部线程 join 后调用 `arcx_context_reset_cancel(ctx, &err)`，同时验证 POSIX `clear_seq` 使用 `memory_order_seq_cst` / `__ATOMIC_SEQ_CST` | 返回 `ARCX_STATUS_OK`，`is_cancelled == 0`，可反复触发取消与检查点 |
| **`T-CTX-12`** | **`PLANNED`** | 跨线程取消与 Owner 销毁/TSan 同步 | `4+` 轮受内部同步原语协调并发压力（worker 轮询 + 1,000 次 `request_cancel`，严格先 `join` 再 `reset`/`destroy`） | Linux Clang 零 suppression TSan `exit=0`；Windows MSVC/Clang 多轮压测退出 `0`（显式标注 `TSAN=NOT_SUPPORTED / NOT_RUN`） |

---

## 2. 跨平台 Mutex、原子代际切片等待与协调器测试矩阵（`T-SYNC-01`–`T-SYNC-14`，第七轮修订）

| 测试 ID | 状态 | 覆盖项 | 测试方法与故障/注入条件 | 预期行为、返回值 & 清理断言 |
|---|---|---|---|---|
| **`T-SYNC-01`** | **`PLANNED`** | Init 成功标志、逐步清理与真实 POSIX `errno` 传递 | 正常 `init`/`destroy`；先置 TLS 脏 `errno = EAGAIN` 后分别注入 `pthread_mutexattr_settype` / `pthread_mutex_init` / **`#if !defined(__APPLE__)` `pthread_condattr_setclock(CLOCK_MONOTONIC)`** / `pthread_cond_init` 失败，以及对 `initialized == 1` 重复调用 `init`（macOS 差异单独记为 `OPEN-03`） | 成功仅在全步骤完成后保持 `initialized == 1` 返 `0`；失败逐步释放已建 `attr`、保持 **`initialized == 0`** 返 `-1` 且 `errno` 精确等于注入 error（无 `EAGAIN` 污染、Linux `CLOCK_MONOTONIC` 失败绝不回退 `CLOCK_REALTIME`）；重复调 `init` 返 `-2`；ASan/LSan 0 泄漏 |
| **`T-SYNC-02`** | **`PLANNED`** | Mutex 多线程互斥、`trylock` 非阻塞与 `errno`/`LastError` 隔离 | 8 线程分别通过 `lock/unlock` 与 `trylock` 配对更新共享结构各 `50,000` 次；预置脏 TLS `errno=EPERM` / Win32 `SetLastError(ERROR_ACCESS_DENIED)` 测空闲/持锁/同线程 `NORMAL` 自重入；**POSIX-only 注入 `EAGAIN`/`EINVAL`**（Win32 `TryAcquireSRWLockExclusive` 返 `BOOLEAN`，仅前置校验返 `ERROR`） | 校验和 `400,000`，TSan `0` 竞争；`ACQUIRED (0)`/`BUSY (1)` 下 POSIX `errno == 0`、Win32 不读 `LastError`；同线程 `NORMAL` 返 `BUSY (1)` 零死锁；POSIX 注入返 `ERROR (-1)`、`errno == rc`、`0` `unlock` |
| **`T-SYNC-03`** | **`PLANNED`** | Mutex 生命周期边界、`EBUSY` 保活与 Windows 无 `memset` 销毁 | 1) 传 `NULL`/`!initialized` 给 `destroy`/`lock`/`unlock`；2) 零使用者销毁后再重复 `destroy`/`lock`/`unlock` 并重 `init`（Win32 必调 `InitializeSRWLock`）；3) POSIX mock 钩子注入 `pthread_mutex_destroy` 返 `EBUSY`（注明 POSIX.1-2017 中 `EBUSY` 属可选 QoI）；4) 测 `pthread_mutex_unlock` 失败返 `-1`+`errno=saved_rc` 不重试；5) 审计 Win32 `destroy` 零 `memset` | 参数校验返 `-1`；重复 `destroy` 返 `-1`；`EBUSY` 返 `-1`、`errno == EBUSY` 且 **`m->initialized` 严格保持 `1`**；Win32 正常 `destroy` 仅清 `initialized = 0`（不代表 OS 确认空闲） |
| **`T-SYNC-04`** | **`PLANNED`** | CondVar `signal` 单唤醒与 `broadcast` 全唤醒 | `signal` 唤醒 1 个等待者；`broadcast` 唤醒 8 个等待 `predicate` 线程 | 全部退出阻塞，退出后等待者计数归 `0` |
| **`T-SYNC-05`** | **`PLANNED`** | Timed Wait 固定边界（`0` / `20` / `60000` / **`>60000` & `UINT32_MAX` 严格拒绝**） | 无信号下测 `timeout_ms = 0`, `20`, `60000`；负向传 `60001u` 与 `UINT32_MAX`（macOS `pthread_cond_timedwait_relative_np` 伪唤醒须重算剩余超时，单独标注 `OPEN-03`） | `[0..60000]` 返 `TIMEOUT (1)` 且锁仍持有；`60001u` 与 `UINT32_MAX` 返 `PRECHECK (-1)`（`EINVAL`/`ERROR_INVALID_PARAMETER`），绝不传 `INFINITE`，锁 HELD |
| **`T-SYNC-06`** | **`PLANNED`** | Timed Wait 超时前唤醒 & 唤醒/超时竞争 | 等待 `500 ms` 提前 `signal`；高压随机 `0–5 ms` 信号 vs 超时竞争 | 早期唤醒返 `SIGNALED (0)`；竞争下 `while (!pred)` 零丢信且锁已重获 |
| **`T-SYNC-07`** | **`PLANNED`** | Spurious Wakeup 抗性与无等待者空发 Signal/Broadcast | 发额外 `signal`/`broadcast`；无等待者及 `!c->initialized` 防护 | `while` 免疫伪唤醒；空等待者返 `0`；未初始化返 `-1` |
| **`T-SYNC-08`** | **`PLANNED`** | 多等待者零等待销毁守卫、`EBUSY` 保留与 Win32 无 `memset` 重初始化 | 8 等待者退出并在锁内完成 `active_waiters--` 至 `0` 且**确认全部并发 `signal`/`broadcast` 均已完成（同步/join）**后解锁再 `destroy`（100 轮，Win32 必调 `InitializeConditionVariable`）；POSIX mock 注入 `EBUSY`（注明 POSIX.1-2017 Issue 7 已移除 `pthread_cond_destroy` 规范 `EBUSY`） | 正常 100 轮 0 故障、0 泄漏；mock `EBUSY` 返 `-1` (`errno == EBUSY`) 且 `c->initialized == 1` |
| **`T-SYNC-09`** | **`PLANNED`** | 底层 `cond` 错误路径 vs 无锁 `wait_slice_ms` 错误路径分离注入 | **A. 底层 Cond（持锁态）：** `PRECHECK` vs `NATIVE`。<br>**B. 无锁 `wait_slice_ms`（零持锁态）：** `slice_ms = 0/1/5/60000/60001/UINT32_MAX`、POSIX `EINTR` 早醒（含信号风暴）、非 `EINTR` OS 错、Win32 `Sleep` 早醒/迟醒容忍及 `SetLastError(0)` | A1 返 `PRECHECK (-1)`（锁 HELD）；A2 返 `NATIVE (-2)`（锁 `INDETERMINATE` **禁 `unlock()`** 并 `latch_poison`）。<br>B：`0` 调 `yield` 返 `0`；`EINTR` 早退返 `0` (`errno==0`)；`>60000` 返 `-1` (`EINVAL`)；非 `EINTR` 错返 `-1` 触发 `latch_poison` |
| **`T-SYNC-10`** | **`PLANNED`** | 有限切片 (`<= 5u ms`) Cancel + Deadline 复合等待与真实时延实测 | 无 Coordinator Mutex 依赖跑 1,000 次取消与超时等待，记录 OS/CPU/timer 分辨率（Win32 `GetSystemTimeAdjustment` 注明返回**基础**时钟增量，非 `timeBeginPeriod` 动态值；注明 ARM64 core parking/timer coalescing 差异） | 返 `CANCELLED` / `RESOURCE_LIMIT`；**记录真实 `min / p50 / p95 / max` 分布；严禁将 `<= 5 ms` 或 `<= 30 ms` 作实时保证或 SLA**；Win32 调用方按 `QPC` 实耗判超 |
| **`T-SYNC-11`** | **`PLANNED`** | Watchdog 自检死锁监控 & Sanitizer 全通道 | `10s` Watchdog + 1 个负向挂死自检；覆盖：Linux GCC/Clang **23.1.7**（Debug/Release + `ASan+UBSan` + `detect_leaks=1`）、**Linux Clang 23.1.7 零 suppression TSan**（明确 GCC TSan 为可选对照）、Windows MSVC/Clang **23.1.7**（Debug/Release，**显式标 `TSAN=NOT_SUPPORTED / NOT_RUN`**）、**Windows ARM64**（单独构建报告；macOS 运行时单独标 `OPEN-03 DEFERRED`） | Watchdog 负向确实中止；全通道退出 `0` |
| **`T-SYNC-12`** | **`PLANNED`** | 原生存储、高位位模式 `4..7`、对齐、`ARM64 /volatile:iso`、静态禁令与 `30/30` ABI | 1) `_Static_assert` + **`offsetof % _Alignof`** 检查（`LONG`, `arcx_plat_atomic_u32`, `SRWLOCK`, `CONDITION_VARIABLE` 含 `/Zp1`）；2) 测 **`state=4 (0x80000000u)`、`5 (0xA0000000u)`、`6 (0xC0000000u)`、`7 FINALIZING (0xE0000000u)`** 拼解包；3) 编译：MSVC x64 `/W4 /WX`、**MSVC ARM64 `/std:c11 /volatile:iso /W4 /WX`（独立报告，绝不拿 x64 冒充 ARM64）**、Clang `-Wsign-conversion -Wcast-qual -Werror`（含检查 `cmake/ArcxCompilerWarnings.cmake` 启用 `-Wcast-qual` 与修补后 `platform_win32.c:36`）；4) 静态扫描：禁 Win32 `destroy` `memset`/`ZeroMemory`/`RtlZeroMemory`/`SecureZeroMemory`/`RtlSecureZeroMemory`；禁 Coordinator 引用 `arcx_plat_cond`/`probe_cond`/`zip_gate_cond`/`pthread_cond_*`/`CONDITION_VARIABLE`/`SleepConditionVariableSRW`/`pthread_mutex_lock`/`AcquireSRWLockExclusive`/`AcquireSRWLockShared`/`TryAcquireSRWLockShared`；禁裸 `a->raw`、禁 `*_seq` `<`/`>` 比较、禁盲写 `coord_ctrl` / 8 变迁函数外修改 `coord_ctrl`、禁 `Interlocked*_nf`；5) 审计 `include/arcx/` 零泄漏与 `30/30` 白名单 | `ARCX_API_FROZEN == 0`，精确 **30/30** 导出，零警告、零高位 UB |
| **`T-SYNC-13`** | **`PLANNED`** | **Coordinator 终审并发矩阵：`A–I` + `13J` (9 子项) + Shutdown 新增场景 `J–O`（第七轮完整扩充）** | 见下表 §2.1 完整逐场景展开（全部 **`PLANNED`**，严禁 `pthread_barrier_t`，前置持有独立旧 `report_0`） | 全子项严格满足各自不变量、零 UAF/UB/数据竞争、零虚假 `PASS` |
| **`T-SYNC-14`** | **`PLANNED`** | **POSIX `pthread_*_init` 属性销毁回滚与双重失败标准隔离矩阵** | 脏 TLS `errno=EPERM` 下注入 A/B/C/D 四分支（§3.1），验证 TLS `arcx_plat_sync_diag` | **A：** 回滚 `==0` 清 `initialized=0`、`-1`、`errno==rc_ad`、**`attr_destroy` 计 `== 1`**、**`primary_err==rc_ad`、`attr_cleanup_unconfirmed==1`**。<br>**B：** 保 `initialized=1`、`-2`、`errno==rc_del`、**`primary_err==rc_del`、`secondary_attr_destroy_err==rc_ad`、`attr_cleanup_unconfirmed==1`**。<br>**C：** `initialized=0`、`-1` (`saved_primary_rc`)、`attr_destroy` 计 `== 1`、**`primary_err==saved_primary_rc`、`secondary_attr_destroy_err==rc_ad`、`attr_cleanup_unconfirmed==1`**。<br>**D：** `attr_destroy` 计 `== 0`、`initialized=0`、`-1` (`rc`)、`primary_err==rc`、`attr_cleanup_unconfirmed==0` |

### 2.1 `T-SYNC-13` 完整子场景表（保留 `A–I`，扩齐 `13J-1..9` 与独立新场景 `J–O`，全 `PLANNED`）

| 子编号 | 状态 | 场景名称 & 线程时序 / 故障注入 | 预期结果与严格断言 |
|---|---|---|---|
| **`13A`** | **`PLANNED`** | 入口锁 TOCTOU（含 **`lock_or_poison()` 内部** `load_seq == ACTIVE` 与 `trylock` 间暂停！） | `POISONED (4)` 终态后共享写入 `== 0`；无阻塞挂死；`report_0` 有效 |
| **`13B`** | **`PLANNED`** | `begin_commit`/`end_commit` 提交竞态：`B1` 持许可调 `lock_or_poison` 后毒化（不再允许无许可持锁！）；`B2` 写前/写中 `POISONING`；`B3` `publish_gate()` 前毒化；`B4` 毒化后再 `begin_commit` | `POISONED` 后零写入；`B3` `*out_report == NULL` (`ARCX_ERR_INTERNAL`) |
| **`13C`** | **`PLANNED`** | 获锁与 `POISONED` 并发：`C1` `trylock == ACQUIRED` 后并发毒化；`C2` `NATIVE (-2)` `INDETERMINATE` | `C1` 0 写入且配对 `unlock` 计 `+1`；`C2` `unlock` 计 **`== 0`** |
| **`13D`** | **`PLANNED`** | `Shutdown 5000 ms` 全路径：时钟错 (`now==0`/`now<start`)、单次醒来越过 `5000 ms`、健康 `BUSY` 超时（**`ARCX_COORD_LOCK_ERR_BUSY_TIMEOUT`**）、排空超时、正常 `DRAINING -> FINALIZING -> DESTROYED (6)`、并发重复 `Shutdown`（返 `ERR_DRAINING` 不销毁）、`QUARANTINED` 拒重 init | 时钟错返 `INTERNAL`+`QUARANTINED`；`BUSY`/排空超时返 `ARCX_ERR_BUSY`+`QUARANTINED`（`0` `destroy`）；正常置 `DESTROYED (6)` 返 `OK`；重复 `Shutdown` 零并发 `destroy` |
| **`13E`** | **`PLANNED`** | 故障 Mutex 永不释放：等待者处于无锁切片等待期间毒化 | 全部等待者零接触故障锁，无锁察觉 `POISONING`/`POISONED` 退出 |
| **`13F`** | **`PLANNED`** | 四路径并发 `POISONED`：Single-Flight / BudgetPool / ZIP Gate / `DRAINING` 等待时毒化 | 全部零锁安全退出 |
| **`13G`** | **`PLANNED`** | 低阶 CondVar 超时重取竞争证伪（非 Coordinator 测试 mutex+cond；持锁 `50 ms >> 5 ms`） | 实证 `t_return >= t_unlock` (`>> 5 ms`)，重持锁、`errno == 0` |
| **`13H`** | **`PLANNED`** | 方案 B `publish_gate()`（验 `ARCX_COORD_GET_STATE(...) == ACTIVE`）与 `*out_report` 写入竞态 | ThA 过 `publish_gate()` 后暂停，ThB 毒化至 `POISONED`，ThA 交付完整 `*out_report`（`OK`，零共享写入，不可误断言 `NULL`） |
| **`13I`** | **`PLANNED`** | `notify_seq` 32-bit 回绕 (`UINT32_MAX - 1 -> 0 -> 1`) + 三域隔离 + `POISONED` 优先 | `!=` 比较零漏醒；Win32/POSIX 均返新值；`POISONED` 优先于 `seq` 变动 |
| **`13J-1`** | **`PLANNED`** | Permit：单 Permit 正常 `begin_commit` / `end_commit`（含 `ARCX_COORD_COMMIT_PERMIT_INIT`） | `active: 0->1->0`, `commits: 0->1->0`, `out_post_state == ACTIVE`（局部 `next_st`） |
| **`13J-2`** | **`PLANNED`** | Permit：同线程同一 `&permit_A` 连续双重 `end_commit`（同时 ThB 持独立 `&permit_B` 保持 `c == 1`！**严格遵守方案 A，禁止跨线程共享 `&permit_A`**） | 第 2 次返 `ERR_INVALID_PERMIT (-6)`；ThB 的 `c == 1` 绝对不被误降为 `0` |
| **`13J-3`** | **`PLANNED`** | Permit：不同 Coordinator 混用（`c1` 许可传给 `end_commit(c2, &p)`）及 `NULL`/已激活 `begin_commit` | 混用返 `ERR_INVALID_PERMIT` 且 **`p.active` 严格保 `1`**（不泄漏 `c1` 计数）；`c==NULL` 返 `INVALID_ARG (-9)`；`out_permit->active!=0` 返 `INVALID_PERMIT` 且不覆盖活许可 |
| **`13J-4`** | **`PLANNED`** | Permit：方案 A 复制与跨线程约束验证（Debug `#if !defined(NDEBUG)` 下验证所有者 TID；静态代码审查/规则禁止 `p2 = p1` 与跨线程传 `&p`；**严禁在测试中无同步跨线程读写普通 `permit.active`**） | Debug 断言捕获误用，Release 测试保持无 UB 数据竞争 |
| **`13J-5`** | **`PLANNED`** | Permit：`8` 线程 × `50,000` 次独立 Permit 并发归还 + `ACTIVE` vs `CLEANUP` `kind` 写权限核验 | 最终 `active_commits == 0`；`CLEANUP` 许可试写 Rows 1–3 或新建 Rows 4–7 必被拒绝 |
| **`13J-6`** | **`PLANNED`** | Permit：`ACTIVE_COMMITS_MAX (0x1FFFFFFFu)` 上限保护 & `0` 下溢保护（含触发 `latch_poison()`） | `MAX` 返 `OVERFLOW (-5)` 零进位至 `DRAINING`；`0` 返 `UNDERFLOW (-7)` 并触发 `latch_poison()` |
| **`13J-7`** | **`PLANNED`** | Permit：CAS 竞争下的精确计数（`(ACTIVE,1)` 并发 `begin_drain`/`latch_poison` + 多 Permit `(POISONING,2)->(3,1)->(4,0)`） | 总递减精确等于持许可数，**精确 1 线程**观察 `POISONED` |
| **`13J-8`** | **`PLANNED`** | Permit：持许可线程异常退出 / 漏调 `end_commit`（`12a`: `DRAINING`; `12b`: `POISONING`） | `12a` 等满 `5000 ms` -> `QUARANTINED (5)`、`0` `destroy`、`ARCX_ERR_BUSY`；`12b` 停驻 `POISONING` -> Shutdown **不调 `try_quarantine`**、`0` `destroy`、`ARCX_ERR_INTERNAL` |
| **`13J-9`** | **`PLANNED`** | Permit：全部 **12 条退出路径**收尾 + 逐字段（含 **Rows 10–12 `sf_budget_seq`/`zip_gate_seq`/`drain_seq`**）禁 `end_commit` 后写检查 | 12 路径全 `active_commits == 0`、`budget == 0`、`in_flight == 0`、`zip_gate_busy == 0`、`zip_gate_waiters == 0`；`end_commit` 后零 `inc_seq` 与零 `c->coord_ctrl` 重读 |
| **`13-J`** | **`PLANNED`** | **Shutdown 场景 J（预算非零）：** `in_flight == 0` 但人为注入 `active_probe_budget_bytes != 0` | Shutdown 停在 Step 1，`FINALIZING`/`DESTROYED` 禁入，`destroy` 计 `== 0`，超时进 `QUARANTINED (5)` |
| **`13-K`** | **`PLANNED`** | **Shutdown 场景 K（ZIP Gate 忙碌）：** `zip_gate_waiters == 0` 但 `zip_gate_busy == 1` | Shutdown 停在 Step 2，`destroy` 计 `== 0`；释放 `zip_gate_busy: 1->0` 必增 `drain_seq` 后方可继续排空；否则超时进 `QUARANTINED (5)` |
| **`13-L`** | **`PLANNED`** | **Shutdown 场景 L（Trylock 入口竞争）：** L1) 内部 Option B1 + `FINALIZING`：ThA 持许可暂停于 `lock_or_poison` 的 `trylock` 前，ThB 调 Shutdown；L2) 外部 Option A 文档契约测试：禁止未 join 的外部线程并发 `free(c)` | L1) ThB 见 `commits >= 1` 绝不进 `FINALIZING`/`destroy`（零 UB/UAF）；L2) `DESTROYED (6)` 后仅在 join 完成前提下释放/重 init |
| **`13-M`** | **`PLANNED`** | **Shutdown 场景 M（`DRAINING` 清理许可竞争）：** ThA 正在持 `CLEANUP` 许可执行 `unlock -> inc_seq -> end_commit`，ThB 连续检查 `begin_finalize` | `CAS((DRAINING,0)->(FINALIZING,0))` 在 ThA `end_commit` 前必败；`inc_seq` 完成先于 `FINALIZING`/`destroy`，零提前销毁 |
| **`13-N`** | **`PLANNED`** | **Shutdown 场景 N（部分原生 `destroy` 失败）：** 分别注入：① 首锁 `cache_mutex` 失败（遇错即停，`zip_gate_mutex` 保 `LIVE`）；② **Order 1**（`cache==0`, `zip!=0` 如 POSIX mock `EBUSY` / Win32 预检错）；③ **Order 2**（reverse hook: `zip==0`, `cache!=0`）；随后重复调 `Shutdown()` 与尝试重 `init` | 全分支转 **`QUARANTINED (5)`**（绝不置 `DESTROYED`、绝不重 `init` 已毁锁）；记录逐锁状态与错误码（`EBUSY -> ARCX_ERR_BUSY`, 其他 -> `ARCX_ERR_INTERNAL`）；重复 `Shutdown` 调 `destroy` **`0` 次**；重 `init` 必拒；宿主内存不释放 |
| **`13-O`** | **`PLANNED`** | **Shutdown 场景 O（Shutdown 与 Poison 全部 4 种竞争序）：** O1) Shutdown 先 CAS 到 `DRAINING`；O2) Poison 先入 `POISONING`；O3) Poison 已达 `POISONED` 后 Shutdown 开始；O4) Shutdown 即将 `FINALIZING` 或已赢取 `FINALIZING` 时并发 `latch_poison()` | O1/O2 胜者生效不互覆；O3 Shutdown 返 `INTERNAL` 零 `destroy`、不调 `try_quarantine`；O4 若 `latch_poison` 先赢 `(2,0)->(4,0)` 则 `begin_finalize` 必败零 `destroy`；若 `begin_finalize` 先赢 `(2,0)->(7,0)` 则 `latch_poison` 返 `ALREADY_STATE` **绝不把已销毁锁覆写为 `POISONED`** |

---

## 3. 跨平台测试证据记录与真实报告规范

后续经批准执行时，必须完整记录并上报：OS/版本、编译器/版本（Linux GCC/Clang **23.1.7**、Windows MSVC/Clang **23.1.7**）、构建类型、Windows **x64 与 ARM64 (`/std:c11 /volatile:iso`) 分开上报**、macOS 差异单独标 `OPEN-03 DEFERRED`、`cmake`/`ctest` 原始命令、实测取消延迟分布统计表、**Windows TSan 明确标为 `NOT_SUPPORTED / NOT_RUN`**。当前本表全部 `T-CTX-*` 与 `T-SYNC-*` 用例**尚未执行，全部保持 `PLANNED`**。
