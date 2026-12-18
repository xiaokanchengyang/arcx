# ARCX `P1-03-02` 跨平台同步原语设计规范（Platform Sync Abstraction）

- **状态：** `PROPOSED_FOR_PREREQUISITE_REVIEW`（**仅设计文档，本轮不修改 `src/libarcx/platform/` 源码，未经独立批准前绝不提前实现 C 代码**）
- **归属层：** 内部平台适配层 `src/libarcx/platform/platform.h`、`platform_posix.c`、`platform_win32.c`（**严禁暴露入 `include/arcx/` 公共头文件，维持 30/30 导出符号与 `ARCX_API_FROZEN == 0`**）
- **服务目标：** 支撑未来 `P1-03-02` Backend Manager 的 **Single-Flight**、`<= 32 MiB` 全局协作预算池、`arcx_zip_probe_gate`、内部 cache/`in_flight` 协调及安全销毁期唤醒（彻底取代禁止使用的 `pthread_barrier_t`）。

---

## 1. 设计目标与跨平台选型权衡

1. **为什么不直接使用 `<threads.h>`（C11 `mtx_t` / `cnd_t`）？**
   - `<threads.h>` 在较旧 macOS / 部分 MinGW / glibc 版本支持参差，且 Windows MSVC/SDK 原生 **`SRWLOCK` + `CONDITION_VARIABLE`**（自 Windows Vista 起系统内建，无堆分配、仅 1 指针大小、`InitializeSRWLock` 永不失败）配合 POSIX **`pthread_mutex_t` + `pthread_cond_t` (`CLOCK_MONOTONIC`)** 能与现有 [`platform_posix.c`](src/libarcx/platform/platform_posix.c) / [`platform_win32.c`](src/libarcx/platform/platform_win32.c) 无缝集成并获得 Clang `TSan` 与 MSVC 原生完整插桩识别。
2. **明确绝不伪装平台差异原则（§4.1 & §4.3）：**
   - Windows `SRWLOCK` 为 `1` 指针无内核句柄结构，**初始化不会失败且无销毁释放 syscall**；而 POSIX `pthread_mutex_t` / `pthread_cond_t` 带显式 `init` 与 `destroy` 校验。
   - **选型策略：** 统一对外提供显式 `init()` 与 `destroy()` 生命周期边界（Windows 侧 `destroy()` 仅校验指针并调试清零/诊断，绝不隐瞒两者底层差异），并在文档中明记两种行为边界。

---

## 2. 内部同步抽象接口草案（仅限 `src/libarcx/platform/platform.h`）

```c
typedef struct arcx_plat_mutex {
#if defined(_WIN32)
    /* Windows native SRWLOCK (opaque storage sized to pointer) */
    void *opaque_ptr;
#else
    pthread_mutex_t native;
#endif
    uint8_t initialized;
} arcx_plat_mutex;

typedef struct arcx_plat_cond {
#if defined(_WIN32)
    /* Windows native CONDITION_VARIABLE (opaque storage sized to pointer) */
    void *opaque_ptr;
#else
    pthread_cond_t native;
#endif
    uint8_t initialized;
} arcx_plat_cond;

typedef enum arcx_plat_wait_result {
    ARCX_PLAT_WAIT_SIGNALED = 0,
    ARCX_PLAT_WAIT_TIMEOUT  = 1,
    ARCX_PLAT_WAIT_ERROR    = -1
} arcx_plat_wait_result;

/* Non-recursive mutex (returns 0 on success, -1 on invalid arg / OS init/op error) */
int arcx_plat_mutex_init(arcx_plat_mutex *m);
int arcx_plat_mutex_destroy(arcx_plat_mutex *m);
int arcx_plat_mutex_lock(arcx_plat_mutex *m);
int arcx_plat_mutex_unlock(arcx_plat_mutex *m);

/* Monotonic-clock-aware condition variable bound to arcx_plat_mutex */
int arcx_plat_cond_init(arcx_plat_cond *c);
int arcx_plat_cond_destroy(arcx_plat_cond *c);
int arcx_plat_cond_wait(arcx_plat_cond *c, arcx_plat_mutex *m);
arcx_plat_wait_result arcx_plat_cond_timedwait_ms(
    arcx_plat_cond *c,
    arcx_plat_mutex *m,
    uint32_t timeout_ms
);
int arcx_plat_cond_signal(arcx_plat_cond *c);
int arcx_plat_cond_broadcast(arcx_plat_cond *c);
```

> **类型隔离注释：** 实际落地 `platform.h` 时，Win32 端使用与 `<windows.h>` `SRWLOCK` / `CONDITION_VARIABLE` 等尺寸对齐的抽象字段并在 `platform_win32.c` 用 `_Static_assert(sizeof(...) >= sizeof(SRWLOCK))` 校验，确保 `platform.h` 自身依然不直接 `#include <windows.h>`；POSIX 端 `platform.h` 按需引用 `<pthread.h>`（绝不被 `include/arcx/` 任何公共头包含）。

---

## 3. POSIX 与 Windows 逐项映射及语义契约

### 3.1 Mutex 抽象设计（§4.1）

| 契约维度 | POSIX 映射 (`pthread_mutex_t`) | Windows 映射 (`SRWLOCK`) | 统一行为契约 |
|---|---|---|---|
| **非递归锁语义** | 初始化显式设置 `pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_NORMAL)`（或 Debug 构建可选 `PTHREAD_MUTEX_ERRORCHECK` 检测自死锁，绝非 `PTHREAD_MUTEX_RECURSIVE`），初始化完毕即调用 `pthread_mutexattr_destroy(&attr)` | `SRWLOCK` 原生**严格非递归**：同线程二次 `AcquireSRWLockExclusive` 直接死锁，完全禁止递归加锁 | **严格非递归**；Backend Manager 严禁自嵌套持同锁 |
| **初始化失败 & 清理** | `pthread_mutexattr_init` / `settype` / `pthread_mutex_init` 任一失败即销毁 `attr`、保持 `initialized = 0` 并返 `-1`（`errno` 保留） | `InitializeSRWLock` 为无失败 void 函数；仅校验 `m != NULL` 并置 `initialized = 1` | 返回 `0` 表成功、`-1` 表失败；失败路径不遗留部分初始化对象 |
| **销毁前置条件** | 必须已解锁且零线程等待/持有；`pthread_mutex_destroy` 若返 `EBUSY` 等错误则返 `-1`；先置 `initialized = 0` | `SRWLOCK` 无 OS destroy API；必须已解锁且零等待者，`destroy()` 仅核验 `m != NULL && m->initialized` 并置 `0` | 非法重复销毁或传 `NULL` 返回 `-1`；**严禁在持锁或有等待线程时销毁** |
| **Lock / Unlock 错传播** | `lock`/`unlock` 非 `0` 返回（含 `!m->initialized`）返回 `-1` 并在内部 fail-closed | 仅做 `m != NULL && m->initialized` 前置判断后调 `Acquire`/`ReleaseSRWLockExclusive`（Win32 无返回错机制） | 上层遇 `-1` 一律视为 `ARCX_ERR_INTERNAL` 立即中止并清理 |

### 3.2 Condition Variable 抽象设计（§4.2）

1. **绑定约束：** 每个 `arcx_plat_cond` 必须严格搭配同一组状态协议对应的 `arcx_plat_mutex` 使用；禁止多个不同互斥锁在同一时刻并发等待同一个 `arcx_plat_cond`。
2. **原子释放与重获：**
   - **POSIX：** `pthread_cond_wait` / `pthread_cond_timedwait` 原子释放 `m->native` 并阻塞，醒来（无论信号、超时或虚假唤醒）后**必然重新持有 `m->native`**。
   - **Windows：** `SleepConditionVariableSRW(c, m, dwMs, 0)`（Flags=`0` 表排他锁）原子释放 `SRWLOCK` 并挂起，返回前**必然重新持有 `SRWLOCK`**（若参数无效 `BOOL FALSE` 且非 `ERROR_TIMEOUT`，**注意检查 `ERROR_TIMEOUT` vs 其他 Win32 错误；若 `GetLastError()` 非 `ERROR_TIMEOUT` 且锁未重获风险不可控时，仅当先验传入合法未初始化/指针时拒绝进入调用避免未重获锁风险！**）。
3. **Spurious Wakeup & Predicate 循环：** 两端均允许虚假唤醒；调用方**必须**始终在 `while (!predicate && ...)` 循环内调用 `wait` / `timedwait_ms`。
4. **Signal vs Broadcast：**
   - `arcx_plat_cond_signal`：唤醒至少 1 个等待者（`pthread_cond_signal` / `WakeConditionVariable`）；用于单一资源槽位让渡（如 `zip_gate` 释放）。无等待者时安全无操作返回 `0`。
   - `arcx_plat_cond_broadcast`：唤醒全部等待者（`pthread_cond_broadcast` / `WakeAllConditionVariable`）；用于全局 `probe_epoch` 变迁、Single-Flight 完成结果发布或 teardown 关闭唤醒。无等待者时安全无操作返回 `0`。
5. **初始化失败与销毁前保证：**
   - **POSIX：** `pthread_condattr_init(&attr)` -> `pthread_condattr_setclock(&attr, CLOCK_MONOTONIC)` -> `pthread_cond_init(&c->native, &attr)` -> `pthread_condattr_destroy(&attr)`；任一步失败均清理 `attr`、保持 `initialized = 0` 并返 `-1`。
   - **Windows：** `InitializeConditionVariable` 无失败返回；`initialized = 1`。
   - **销毁边界：** 销毁前模块必须先设置关闭标志、在持锁状态下 `broadcast` 唤醒全部等待者并等待活跃/等待计数（如 `waiters == 0 && active == 0`）归零后，方可调用 `arcx_plat_cond_destroy(c)`；绝不允许对尚有挂起等待者的 Condition 执行销毁。

---

## 4. Timed Wait 的跨平台时间语义（§4.3 专项审查）

这是跨平台最易发生微妙行为差异的环节，明确规定以下强制语义：

1. **禁止使用 wall clock：**
   - POSIX `pthread_cond_t` 默认关联 `CLOCK_REALTIME`（会因 NTP/系统改时突变）。**本设计强制使用 `pthread_condattr_setclock(&attr, CLOCK_MONOTONIC)`**。
   - 若目标类 POSIX 平台不支持 `CLOCK_MONOTONIC` condattr（`pthread_condattr_setclock` 返回非 `0`），`arcx_plat_cond_init()` **必须直接返回 `-1` 失败**，绝不静默降级为 `CLOCK_REALTIME`！
2. **POSIX 单调绝对截止时间安全换算（零整数溢出）：**
   - 计算当前时间：`clock_gettime(CLOCK_MONOTONIC, &now)`；若返回非 `0` 直接返回 **`ARCX_PLAT_WAIT_ERROR`**（绝不误返 Timeout）。
   - 限制参数边界：**`timeout_ms == 0u`** 表示执行一次极短超时/零等待探测（`abs = now`，仅让出或立即检出信号/超时）；为避免无意义无限阻塞或秒级 `time_t` 溢出，`timeout_ms` 上限限制为 `<= 60000u`（或由调用方限制为切片，即使传较大值亦显式防护 `time_t` 加法溢出）：
     ```c
     uint64_t add_ns = ((uint64_t)timeout_ms % 1000u) * UINT64_C(1000000);
     uint64_t total_ns = (uint64_t)now.tv_nsec + add_ns;
     time_t add_sec = (time_t)(timeout_ms / 1000u) + (time_t)(total_ns / 1000000000u);
     /* Check time_t overflow before abs.tv_sec = now.tv_sec + add_sec */
     ```
   - 调用 `int rc = pthread_cond_timedwait(&c->native, &m->native, &abs);`：
     - `rc == 0` -> **`ARCX_PLAT_WAIT_SIGNALED`**
     - `rc == ETIMEDOUT` -> **`ARCX_PLAT_WAIT_TIMEOUT`**
     - 其余任何 `rc != 0`（如 `EINVAL`、`EPERM`）-> **`ARCX_PLAT_WAIT_ERROR`**（**严禁把非 `ETIMEDOUT` 错误归类为 `TIMEOUT`**）。
3. **Windows 原生相对毫秒语义与 `INFINITE` 防护：**
   - `SleepConditionVariableSRW` 第 3 参数为相对等待毫秒数 `DWORD dwMilliseconds`，Windows 内核内部基于系统单调 tick（不受系统墙钟改动影响）。
   - **`timeout_ms == 0u`**：`SleepConditionVariableSRW(..., 0u, 0)` 立即检查是否已被唤醒或超时（返回 `FALSE` + `ERROR_TIMEOUT` -> `TIMEOUT`）。
   - **禁止误成 `INFINITE` (`0xFFFFFFFFu`)：** 在 `arcx_plat_cond_timedwait_ms()` 中若传入 `UINT32_MAX`（`0xFFFFFFFFu`），**禁止直接传给 `SleepConditionVariableSRW` 造成永久阻塞**（钳制至 `0xFFFFFFFEu` 或拒绝）。
   - 返回处理：
     - 返回 `TRUE` -> **`ARCX_PLAT_WAIT_SIGNALED`**
     - 返回 `FALSE` 且 `GetLastError() == ERROR_TIMEOUT` -> **`ARCX_PLAT_WAIT_TIMEOUT`**
     - 返回 `FALSE` 且 `GetLastError() != ERROR_TIMEOUT` -> **`ARCX_PLAT_WAIT_ERROR`**（**绝不误判为 Timeout**）。
4. **必须公开记录的真实平台差异（不得伪装）：**
   - Windows `SleepConditionVariableSRW` 默认受系统定时器中断周期影响（标准未调高 `timeBeginPeriod` 时约 `15.6 ms` 粒度）；因此在请求 `5 ms` 短切片时，Windows 实测单次等待实际壁钟延迟可能落入 **`1 ms – 16 ms`** 区间（仍在 `T-BM-13d` 要求的 **`<= 30 ms`** 取消响应预算内），而 Linux `CLOCK_MONOTONIC` 通常为亚毫秒～数毫秒精度。设计文档与测试计划如实反映此差异，**绝不宣称两端调度粒度完全相同**。
5. **信号与超时同时抵达规则：** 无论 `timedwait_ms` 返回 `SIGNALED` 还是 `TIMEOUT`，唤醒后锁已被重新持有，调用方**必须立即先检查实际 Predicate 是否已满足**，再执行 `arcx_context_check_checkpoint()`，从而彻底消除“恰好超时那微秒数据已就绪”造成的误报超时。

---

## 5. 等待中的 Cancel 与 Deadline 检查策略（§4.4）

1. **有限时间片可取消轮询（Finite-Slice Timed Wait + Checkpoint）：**
   - 适用于：a) Single-Flight 同代 `(cache_key, epoch)` 等待；b) `<= 32 MiB` `BudgetPool` 满池等待（B2）；c) `arcx_zip_probe_gate` 序列化等待。
   - **默认建议切片 `ARCX_SYNC_CANCEL_SLICE_MS = 5u`**（可通过基准测试验证调整，不硬编码死在公共 ABI），配合 `T-BM-13d` `<= 30 ms` 取消延迟预算与 Windows ~15.6 ms 时钟滴答特性留足安全余量。
   - 若调用方传入更近的整体剩余 deadline（`rem_ms = max_elapsed_ms - elapsed_ms`），取 **`slice_ms = min(5u, max(1u, rem_ms))`**。
   - **典型等待循环伪代码（Zero-Busy-Wait，不新增任何 Context 回调或公共 API）：**
     ```c
     while (!predicate_satisfied(&state) && !state.closing) {
         st = arcx_context_check_checkpoint(ctx, start_ns, out_err);
         if (st != ARCX_STATUS_OK) {
             /* Already in mutex: rollback owned slot/waiter/budget cleanly, unlock, return st */
             goto cleanup_unlocked;
         }
         uint32_t slice_ms = compute_remaining_slice_ms(ctx, start_ns, 5u);
         arcx_plat_wait_result wr = arcx_plat_cond_timedwait_ms(&cond, &mutex, slice_ms);
         if (wr == ARCX_PLAT_WAIT_ERROR) {
             /* Fail closed with ARCX_ERR_INTERNAL, cleanup & unlock */
             goto internal_err_unlocked;
         }
         /* Re-evaluate predicate first before next checkpoint */
     }
     ```
   - **注意要点：** `arcx_context_check_checkpoint(ctx, start_ns, out_err)` 虽然不耗系统调用锁，但建议不要在 `out_err` 分配时把复杂工作留在不可控路径——此处命中取消/超时后会先退出循环、做干净内存状态清理与释锁再返回；且 `ctx->cancel_flag` 纯原子读、时钟读均为非阻塞只读操作，**不会引入任何新锁嵌套**！

---

## 6. 锁关系表、层级顺序与死锁预防分析（§4.5）

### 6.1 锁职责与嵌套矩阵（仅设计规划，本轮不实现）

> **核心架构决策：** 为彻底消除 `cache_mutex` 与外部独立 `budget_mutex` 之间产生多锁交替加锁顺序复杂度，**推荐将 `intrinsic_cache`、`in_flight` 槽位表、全局 `probe_epoch` 及 `active_probe_budget_bytes` 预留会计统一归由同一把微秒级 `cache_mutex + probe_cond` 护持**（内存预留仅仅是一次整型加减与条件判定，耗时数十纳秒！）。若未来因扩展需要拆出独立 `budget_mutex`，必须严格置于 `cache_mutex -> budget_mutex` 唯一单向偏序之内；但当前首选单锁合并 `cache/in_flight/budget` + 独立零嵌套 `zip_gate_mutex` 方案，使锁层级退化为**深度仅为 1、永不互相嵌套的两把独立叶锁**！

| 同步对象 | 保护数据结构 | 持锁期间允许操作 | 严禁操作 | 允许嵌套对象 |
|---|---|---|---|---|
| **`cache_mutex` + `probe_cond`** | `arcx_runtime_fingerprint`、`probe_epoch`、固有能力热缓存表（`<=512` 条）、`(cache_key, epoch)` `in_flight` 槽位、`active_probe_budget_bytes`（`<= 32 MiB`）、`closing` / `active_waiters` | 微秒级内存查表/深拷贝校验、整型预算预留/归还、`in_flight` 增删、`probe_cond` 等待（wait 期间原子释锁） | **严禁持锁执行 L4 探针**、严禁执行磁盘/内存流 I/O、**严禁请求或等待 `zip_gate_mutex`** | **无**（叶锁，仅单层，或如拆分 `budget_mutex` 则严禁逆序） |
| **`zip_gate_mutex` + `zip_gate_cond`** | `zip_gate_busy`（0/1）、`zip_gate_waiters` | 微秒级检测/置位 `zip_gate_busy`、`zip_gate_cond` 等待（wait 期间原子释锁） | **严禁持 `zip_gate_mutex` 执行慢 ZIP L4 探针本身**（仅护持 `busy` 标志位！）、**严禁请求 `cache_mutex`** | **无**（与 `cache_mutex` **严格零嵌套**） |
| **`arcx_context.cancel_flag`** | 跨线程取消标志（无锁原子） | `set_release` / `load_acquire` | **无任何锁** | 任意上下文安全调用（无死锁可能） |
| **`platform` 全局 hook / once 锁** | 进程初始化状态、测试钩子指针 | 进程引导或单元测试钩子切换 | 绝不在已持 `cache_mutex`/`zip_gate_mutex` 时触发单元测试钩子切换 | 底层原语独立 |

### 6.2 六项死锁与错误路径专项核查清单

1. **反向加锁路径检查：** 任何线程从不持有两把业务锁：`Claim (cache_mutex) -> Unlock -> Acquire ZIP Gate (zip_gate_mutex) -> Unlock -> Run ZIP L4 (无锁!) -> Release ZIP Gate (zip_gate_mutex) -> Unlock -> Commit & Release Budget (cache_mutex) -> Unlock`。两把锁生命周期完全不相交，**数学上不可能形成等待环**。
2. **持锁执行 L4 探针检查：** 全部 L4 实探（包括构建/读写 `struct archive *`、短写回调、`gzip`/`zstd`/`xz`/`zip` 编解码）均**严格位于两锁之外执行**，非 ZIP 探针可跨线程真并行（受 `32 MiB` 预算池整型记账约束）。
3. **持锁期间耗时 I/O 检查：** 两把锁内部只做纯 RAM 表查询/结构体拷贝（微秒级），零文件 I/O、零 `malloc` 重试阻塞，不因内部分配卡死锁。
4. **Predicate 破坏风险检查：** 所有条件变量等待均在 `while` 循环内重检 Predicate；Single-Flight 与 `epoch` 更新必须持 `cache_mutex`，绝不在锁外修改共享结构状态。
5. **错误与取消路径释锁保证：** 所有 `cond_timedwait_ms` 返回 `TIMEOUT` / `ERROR` 后锁仍由当前线程持有；任何取消/超时/OOM 分支退出时**必须**先后执行：释放 `zip_gate_busy`（如曾获取）-> 重新短时锁 `cache_mutex` 归还 `active_probe_budget_bytes`、精确按 `(cache_key, start_epoch)` 清理己有 `in_flight` 槽位（绝不误删新代）并 `broadcast` `probe_cond` -> 立即释放 `cache_mutex` -> 再释放局部句柄并返回错误。
6. **Teardown / 关闭期安全销毁顺序：** Backend Manager 析构函数须执行：`Lock cache_mutex -> shutting_down = 1 -> cond_broadcast(probe_cond) -> while (active_waiters > 0 || in_flight_count > 0) cond_timedwait/wait -> Unlock`（同样排干 `zip_gate_waiters == 0 && zip_gate_busy == 0` 后）-> 再调用 `arcx_plat_cond_destroy` 与 `arcx_plat_mutex_destroy`，保证销毁时刻零线程等待或持锁。
