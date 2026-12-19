# ARCX `P1-03-02` 跨平台同步原语设计规范（Platform Sync Abstraction — 二次修订版）

- **状态：** `PROPOSED_FOR_PREREQUISITE_REVIEW`（**仅设计文档修订，本轮不实现 Mutex / Condition Variable C 代码，不修改任何 `.c`/`.h` 源码，维持 30/30 导出符号与 `ARCX_API_FROZEN == 0`**）
- **目标分支：** `phase1-p1-03-02-prerequisites`（设计修订基于 `85a4a2975c59e2d8fbc046b5a811c517d7ddb770`）
- **归属层：** 内部平台适配层 `src/libarcx/platform/platform.h`、`platform_posix.c`、`platform_win32.c`（**严禁被 `include/arcx/` 任何公共头包含，严禁暴露 OS 原语类型至公共 ABI**）
- **服务目标：** 为未来 `P1-03-02` Backend Manager 的 **Single-Flight**、`<= 32 MiB` 全局协作预算池、`arcx_zip_probe_gate`、内部 cache/`in_flight` 协调及关闭期排空提供可跨平台审计的同步基础（彻底取代禁止使用的 `pthread_barrier_t`）。

---

## 1. 设计目标、原生存储策略与选型依据

### 1.1 直接原生存储（废弃 `void *opaque_ptr`，§6 强制修正）
原设计草案在 `platform.h` 中对 Win32 使用 `void *opaque_ptr` 存在严重 C11 严格别名违规风险（`ISO C11 6.5p7`：`opaque_ptr` 有效类型为 `void *`，强转为 `SRWLOCK *` / `CONDITION_VARIABLE *` 解引用违反 strict aliasing，且仅查 `sizeof` 未验证 `_Alignof`）。

**修订方案（首选原生存储）：**
1. 在**严格私有**的内部头文件 [`src/libarcx/platform/platform.h`](src/libarcx/platform/platform.h) 中，于 `#if defined(_WIN32)` 分支引入 `#ifndef WIN32_LEAN_AND_MEAN` + `<windows.h>`，于 `#else` 分支引入 `<pthread.h>`；
2. 直接在结构体内存储原生类型 **`SRWLOCK native;` / `CONDITION_VARIABLE native;`**（Win32）与 **`pthread_mutex_t native;` / `pthread_cond_t native;`**（POSIX），彻底消除别名强转与对齐失配，并在构建期以 `_Static_assert`（C11）补充结构语义核验；
3. **公共头隔离门禁：** `include/arcx/*.h` 永远不得 `#include "platform/platform.h"` 或 `<windows.h>` / `<pthread.h>`；所有公共构建与消费者继续通过导出表及独立 `-std=c11`/`-std=c++17` 消费者校验（`T-SYNC-12`）。

### 1.2 平台选型对照（绝不隐藏真实平台差异）
- **POSIX：** `pthread_mutex_t`（显式 `PTHREAD_MUTEX_NORMAL` 属性）+ `pthread_cond_t`（强制绑定 `CLOCK_MONOTONIC`）；
- **Windows：** `SRWLOCK` + `CONDITION_VARIABLE`（自 Windows Vista 原生内建、零内核句柄泄漏、严格非递归、支持 `SleepConditionVariableSRW`）。

---

## 2. 内部同步抽象接口草案与错误传递契约

```c
/* Strictly internal: src/libarcx/platform/platform.h (NEVER expose in include/arcx/) */
#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#else
#  include <pthread.h>
#endif

typedef struct arcx_plat_mutex {
#if defined(_WIN32)
    SRWLOCK native;
#else
    pthread_mutex_t native;
#endif
    uint8_t initialized;
} arcx_plat_mutex;

typedef struct arcx_plat_cond {
#if defined(_WIN32)
    CONDITION_VARIABLE native;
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

int arcx_plat_mutex_init(arcx_plat_mutex *m);
int arcx_plat_mutex_destroy(arcx_plat_mutex *m);
int arcx_plat_mutex_lock(arcx_plat_mutex *m);
int arcx_plat_mutex_unlock(arcx_plat_mutex *m);

int arcx_plat_cond_init(arcx_plat_cond *c);
int arcx_plat_cond_destroy(arcx_plat_cond *c);
arcx_plat_wait_result arcx_plat_cond_wait(arcx_plat_cond *c, arcx_plat_mutex *m);
arcx_plat_wait_result arcx_plat_cond_timedwait_ms(
    arcx_plat_cond *c,
    arcx_plat_mutex *m,
    uint32_t timeout_ms
);
int arcx_plat_cond_signal(arcx_plat_cond *c);
int arcx_plat_cond_broadcast(arcx_plat_cond *c);
```

### 2.1 POSIX `pthread_*` 错误返回与唯一 TLS 错误传递规则（§1 强制修正）

**明确标准事实：** 下述全部 POSIX `pthread` 接口**直接以函数 `int` 返回值给出 `0` 或正整数 `errno` 错误码，从不自动设置线程局部 `errno`**；绝对禁止假定它们会修改 `errno`：
1. `pthread_mutexattr_init`
2. `pthread_mutexattr_settype`
3. `pthread_mutex_init`
4. `pthread_mutex_destroy`
5. `pthread_mutex_lock`
6. `pthread_mutex_unlock`
7. `pthread_condattr_init`
8. `pthread_condattr_setclock`
9. `pthread_cond_init`
10. `pthread_cond_destroy`
11. `pthread_cond_wait`
12. `pthread_cond_timedwait`
*(注：`pthread_cond_signal` 与 `pthread_cond_broadcast` 同样直接返回 `int` 错误号而不设置 `errno`。)*

**全平台唯一确定错误传递方案（兼容 `arcx_plat_capture_os_error()`）：**
- **规则 1（进入前零过期错误）：** 任何同步封装函数在进入校验或 OS 调用前清零或按需覆盖自身返回路径错误（绝不把前序无关系统调用残留的 `errno`/`GetLastError()` 透传给调用方）：
  - **POSIX 前置参数校验失败**（如 `NULL`、未初始化、`timeout_ms > 60000u`）：显式置 **`errno = EINVAL;`** 后返回 `-1` / `ARCX_PLAT_WAIT_ERROR`；
  - **Win32 前置参数校验失败**：显式调用 **`SetLastError(ERROR_INVALID_PARAMETER);`** 后返回 `-1` / `ARCX_PLAT_WAIT_ERROR`。
- **规则 2（POSIX `pthread_*` 显式写回 `errno`）：** 在 `platform_posix.c` 中，凡调用任一上述 `pthread_*` 函数得到非 `0` 返回值 `int rc != 0`：
  - 若 `pthread_cond_timedwait` 返回 `rc == ETIMEDOUT` -> 置 `errno = 0;`（或明确走正常 `ARCX_PLAT_WAIT_TIMEOUT`，不进错误采集路径）；
  - 其余**任何** `rc != 0` 失败分支 -> 封装层在销毁临时 `attr`（若有）**之前保留 `int saved_rc = rc;`**，在所有清理完成后显式执行 **`errno = saved_rc;`**（防止 `pthread_mutexattr_destroy`/`condattr_destroy` 意外改动状态），随后返回 `-1` / `ARCX_PLAT_WAIT_ERROR`。
- **规则 3（`clock_gettime` 在 `timedwait_ms` 前清 `errno`）：** `errno = 0;` 后再调用 `clock_gettime(CLOCK_MONOTONIC, &now)`，非 `0` 则立即返回 `ARCX_PLAT_WAIT_ERROR`（若平台极端情况返非 0 且未置 `errno`，兜底置 `errno = EIO`）。
- **规则 4（Win32 失败隔离）：** 调用 `SleepConditionVariableSRW` 前执行 `SetLastError(ERROR_SUCCESS);`；返回 `FALSE` 时读取 `DWORD err = GetLastError();`：仅当 `err == ERROR_TIMEOUT` 返回 `ARCX_PLAT_WAIT_TIMEOUT`，其余任意非超时返回重新保留/恢复 `err`（如意外为 `0` 则兜底 `ERROR_GEN_FAILURE`）并返回 `ARCX_PLAT_WAIT_ERROR`。
- **规则 5（调用方读取铁律）：** 上层在收到 `-1` / `ARCX_PLAT_WAIT_ERROR` 后**必须在执行任何其他系统/库调用前**立刻调用 `arcx_plat_capture_os_error(&dom, &os_code)`，保证采集到的 `errno`（`ARCX_OS_ERR_DOMAIN_POSIX_ERRNO`）与 `GetLastError()`（`ARCX_OS_ERR_DOMAIN_WIN32_ERROR`）绝对真实非过期。

---

## 3. Mutex 与 Condition Variable 精确契约对照表

### 3.1 Mutex 抽象、非递归与 Unlock 前置条件（§2 & §3 强制修正）

| 维度 | POSIX (`pthread_mutex_t`) | Windows (`SRWLOCK`) | 统一设计契约（Release 默认） |
|---|---|---|---|
| **锁类型** | `PTHREAD_MUTEX_NORMAL`（通过 `pthread_mutexattr_init` + `settype` 初始化并随后销毁 `attr`） | 原生排他 `SRWLOCK` | **严格非递归**；同一线程重复 `lock` 导致死锁（UB） |
| **Init 成功标志** | 仅当 `attr_init`、`settype`、`mutex_init` 全返回 `0`（且 `attr_destroy` 收尾）**之后**，才置 `m->initialized = 1`；任一步失败逐步回收 `attr`、保持 **`m->initialized = 0`**、写 `errno = saved_rc` 并返 `-1` | `m == NULL` -> `SetLastError(ERROR_INVALID_PARAMETER)` 返 `-1`；否则 `InitializeSRWLock(&m->native)` **之后**置 `m->initialized = 1` 返 `0` | **只有原生初始化完全成功才置 `initialized = 1`** |
| **Destroy 生命周期** | 校验 `m != NULL && m->initialized == 1`；**先调用 `int rc = pthread_mutex_destroy(&m->native)`**：<br>• `rc == 0` -> **仅此时清除 `m->initialized = 0`** 返 `0`；<br>• `rc != 0`（如 `EBUSY`）-> **保留 `m->initialized = 1`（严禁提前清零破坏状态）**，置 `errno = rc` 返 `-1` | `SRWLOCK` 为用户态指针大小对象，**无 OS destroy API**；校验 `m != NULL && m->initialized == 1` 后调用方已满足无持有/无等待者前置条件，清除 `m->initialized = 0` 并用 `memset(&m->native, 0, sizeof(m->native))` 返 `0` | **只有原生销毁成功才清除 `initialized = 0`**；销毁失败保留真实活状态；已解锁且无等待/持有者为调用方前置条件 |
| **`unlock()` 契约（§2 重点修正）** | `PTHREAD_MUTEX_NORMAL` 对未持有或已解锁互斥量调用 `unlock` 按 POSIX.1-2017 为 **未定义行为（UB）**，**绝不保证返回 `EPERM`/`-1`** | `ReleaseSRWLockExclusive` 返回 `void`，未持有释放为 **未定义行为 / 崩溃（UB）**，绝不能返回 `-1` | **撤回“跨平台非法 Unlock 可返 -1”承诺。** 明确要求：**调用 `unlock` 前锁必须正由当前线程独占持有且 `Lock/Unlock` 严格 `1:1` 配对**作为调用方硬前置条件；仅 `m == NULL || !m->initialized` 确定返回 `-1`（`EINVAL`/`ERROR_INVALID_PARAMETER`）。*(Debug 专项排查可另设独立条件编译宏 `ARCX_DEBUG_SYNC` 走 `PTHREAD_MUTEX_ERRORCHECK` / Win32 原子 `owner_tid`，绝不混入 Release 默认构建。)* |

### 3.2 Condition Variable 生命周期与逐步初始化/销毁规则

| 维度 | POSIX (`pthread_cond_t`) | Windows (`CONDITION_VARIABLE`) | 统一设计契约 |
|---|---|---|---|
| **Init & 时钟强制** | 1) `attr_init(&attr)` -> 2) `condattr_setclock(&attr, CLOCK_MONOTONIC)` -> 3) `cond_init(&c->native, &attr)` -> 4) `condattr_destroy(&attr)`；<br>**任一步失败按步撤销已创建 `attr`（不漏不重）**、保持 `c->initialized = 0`、`errno = saved_rc` 返 `-1`。**不支持 `CLOCK_MONOTONIC` 直接失败，绝不回退 `CLOCK_REALTIME`！** | 校验 `c != NULL` 后调 `InitializeConditionVariable(&c->native)`，成功后再置 `c->initialized = 1` 返 `0` | 仅完整成功后置 `initialized = 1`；强制 `CLOCK_MONOTONIC` |
| **Destroy 前置 & 状态** | 校验 `c != NULL && c->initialized == 1`；调用方**必须先持对应锁确认零等待者** (`waiters == 0`) 并释锁；随后调 `rc = pthread_cond_destroy(&c->native)`：**仅 `rc == 0` 清除 `c->initialized = 0` 返 `0`；`rc != 0` (`EBUSY`) 保留 `c->initialized = 1`、`errno = rc` 返 `-1`** | 无 OS 销毁 syscall（无 `EBUSY` 探测）；校验 `c != NULL && c->initialized == 1`（调用方必先确证零等待者），清 `c->initialized = 0` 与调试清零 `memset` 返 `0` | 条件变量销毁前必须确认零等待者；POSIX 支持真 `EBUSY` 失败保护并保留 `initialized = 1`，Win32 依赖调用方排空保证 |
| **Wait / Signal / Broadcast** | `pthread_cond_wait`/`signal`/`broadcast` 非 `0` 一律设 `errno = rc` 并返错误；无等待者 `signal`/`broadcast` 安全返 `0` | `WakeConditionVariable`/`WakeAllConditionVariable` 无失败返 `0`；需校验 `!c || !c->initialized` 先拦返回 `-1` | Signal 醒 `>= 1`、Broadcast 醒全部等待者；必须 `while (!pred)` 循环防 Spurious Wakeup |

---

## 4. Timed Wait 固定边界与 Wait 错误路径所有权（§4 & §5 强制修正）

### 4.1 固定边界规格（消除“钳制或拒绝”歧义）

针对 `arcx_plat_cond_timedwait_ms(c, m, timeout_ms)` 固定如下单一契约：
1. **前置无效参数与越界校验（绝不进入原生 OS 等待 API）：**
   - `c == NULL || m == NULL || !c->initialized || !m->initialized` -> 设 `errno = EINVAL` / `SetLastError(ERROR_INVALID_PARAMETER)`，直接返回 **`ARCX_PLAT_WAIT_ERROR (-1)`**；
   - **`timeout_ms > 60000u`（显式涵盖 `UINT32_MAX`）：一律参数错误拒绝！** 设 `errno = EINVAL` / `SetLastError(ERROR_INVALID_PARAMETER)`，直接返回 **`ARCX_PLAT_WAIT_ERROR (-1)`**，**绝不钳制、绝不静默截断、绝不把 `UINT32_MAX` (`INFINITE`) 传给 Windows `SleepConditionVariableSRW`！**
2. **有效取值范围 `[0u .. 60000u]`：**
   - **`timeout_ms == 0u`**：执行立即超时检查（POSIX 计算 `abs = now` 调 `pthread_cond_timedwait`；Win32 传 `dwMilliseconds = 0u` 立即返通知/超时）。
   - **`1u <= timeout_ms <= 60000u`**：有限时间片等待（POSIX 使用 `CLOCK_MONOTONIC` 绝对截止时刻 `now + timeout_ms` 并做 `time_t` 溢出防护；Win32 使用相对 `dwMilliseconds = timeout_ms`）。

### 4.2 三种返回结果与每路径 Mutex 所有权明确契约

| 返回值 | 触发条件与映射 | 进入原生 OS API 与否 | 返回后 Mutex 所有权契约 |
|---|---|---|---|
| **`ARCX_PLAT_WAIT_SIGNALED (0)`** | POSIX `rc == 0`；Win32 `SleepConditionVariableSRW == TRUE` | 是 | **明确已重新持有（100% 保证）**；允许伪唤醒，调用方必须在锁内重检 Predicate |
| **`ARCX_PLAT_WAIT_TIMEOUT (1)`** | POSIX `rc == ETIMEDOUT`；Win32 `FALSE && GetLastError() == ERROR_TIMEOUT` | 是 | **明确已重新持有（100% 保证）**；若信号与超时竞发，锁内重检 Predicate 仍可捕获就绪状态 |
| **`ARCX_PLAT_WAIT_ERROR (-1)` — 情形 A（进入前校验/时钟失败）** | 参数校验失败（含 `timeout_ms > 60000u`）或 POSIX `clock_gettime(CLOCK_MONOTONIC)` 失败 | **否（未释放锁）** | **明确保持进入前持有状态（调用方仍持有锁，可安全走持锁清理并 `unlock`）** |
| **`ARCX_PLAT_WAIT_ERROR (-1)` — 情形 B（原生 OS wait 调用自身返回非超时系统错误）** | POSIX `rc != 0 && rc != ETIMEDOUT`（设为 `errno = rc`）；Win32 `FALSE && err != ERROR_TIMEOUT` | 是 | **锁所有权按接口契约声明为“跨平台未保证 / 不确定（INDETERMINATE）”：** POSIX 通常重获（除非锁自身损坏/`EPERM`），Windows 未对任意错误提供等同重获保证；**系统错误严禁误判 `TIMEOUT`**，调用方视之为致命内部错 fail-closed 立即中止，绝不假定必定重新持锁，不可继续盲目循环或吞掉错误 |

---

## 5. 有限切片 Cancel 检查与 Windows 取消延迟真实声明（§8 强制修正）

1. **有限时间片策略（仅推荐切片，非实时 OS 保证）：**
   - 内部推荐切片常量定义为 **`ARCX_SYNC_CANCEL_SLICE_MS = 5u`**，供 Single-Flight、`BudgetPool` 及 `arcx_zip_probe_gate` 轮询调用；
   - **禁止无条件保证 Windows 取消延迟 `<= 30 ms`：** Windows `SleepConditionVariableSRW` 受内核调度队列与默认约 `15.6 ms` 系统定时器中断周期影响（高负载或虚拟机环境下实测单次唤醒亦可能波动），因此 `5 ms` 是**设计轮询切片而非 OS 实时 SLA**；
   - 区分**设计目标**（及时配合协作检查点退出）与**平台真实调度能力**，前置与后续测试矩阵统一要求记录：**测试环境（OS/CPU/负载）、实测延迟样本分布（min / p50 / p95 / max）**，不把硬编码 `<= 30 ms` 当作无条件平台保证。
2. **Opaque `arcx_context` 与 `arcx_context_get_limits()` 安全访问（§7 强制修正）：**
   - `arcx_context` 为严格不透明类型（[`include/arcx/context.h`](include/arcx/context.h#L29)）。Future Backend Manager 与同步等待逻辑**严禁**直接解引用 `ctx->limits`；
   - 在 `arcx_capability_query_run()` / 等待循环中，**必须**通过栈分配局部 `arcx_resource_limits limits;` + **`arcx_context_get_limits(ctx, &limits, out_err)`** 获取 `limits.max_elapsed_ms` 与 `limits.max_codec_memory_bytes`（零堆分配）；
   - 继续严格执行 **`CTX-C1`**：当 `limits.max_elapsed_ms > 0u` 时，必须在入口调用 `start_ns = arcx_context_monotonic_now_ns()`，若 `start_ns == 0u` 立即 fail-closed 返 `ARCX_STATUS_ERROR` (`ARCX_ERR_INTERNAL`)，绝不传入 `0u` 给 `arcx_context_check_checkpoint()`。
   - **切片计算防溢出：** 计算下一次切片时，由已核验的非负 `elapsed_ns` 推算剩余毫秒 `rem_ms = (elapsed_ns / 1000000 >= limits.max_elapsed_ms) ? 0 : (limits.max_elapsed_ms - elapsed_ns / 1000000)`，再取 `slice_ms = (rem_ms < 5u) ? (uint32_t)rem_ms : 5u`（当 `limits.max_elapsed_ms == 0u` 时直接取 `5u`），完全满足 `slice_ms <= 60000u`。
3. **统一 `arcx_plat_atomic_flag_clear_seq` 命名与内存序（§7）：**
   - 核查实码发现 [`platform_posix.c:63`](src/libarcx/platform/platform_posix.c#L63) 为 `arcx_plat_atomic_flag_clear_seq()` 使用了 `memory_order_release`，而 [`platform_win32.c:44`](src/libarcx/platform/platform_win32.c#L44) 使用全栅栏 `InterlockedExchange`（seq_cst）。
   - 本设计明确要求在批准进入 Platform Sync 实现轮次时，将 POSIX `platform_posix.c:63` 同步修正为 **`atomic_store_explicit(&flag->value, 0, memory_order_seq_cst)`**（`__ATOMIC_SEQ_CST`），消除命名与内存序语义不一致（不改公共 ABI）。

---

## 6. 锁关系表与死锁预防分析（保留 `D-BM-21` 零嵌套铁律）

| 同步对象 | 保护数据结构 | 持锁期间允许操作 | 严禁操作 | 允许嵌套对象 |
|---|---|---|---|---|
| **`cache_mutex` + `probe_cond`** | `arcx_runtime_fingerprint`、`probe_epoch`、固有能力缓存表、`in_flight` `(cache_key, epoch)` 槽位、`active_probe_budget_bytes`、`shutting_down` | 微秒级查表/深拷贝校验、整型预算加减、`in_flight` 登记/精确移除、`probe_cond` 等待（wait 期间原子释锁） | **严禁持锁执行 L4 探针**、严禁文件/流 I/O、**严禁请求或等待 `zip_gate_mutex`** | **无**（叶锁） |
| **`zip_gate_mutex` + `zip_gate_cond`** | `zip_gate_busy`、`zip_gate_waiters` | 微秒级置位/读状态、`zip_gate_cond` 等待 | **严禁持 `zip_gate_mutex` 执行耗时 ZIP L4 本身**、**严禁请求 `cache_mutex`** | **无**（与 `cache_mutex` **严格零嵌套**） |
| **`arcx_context.cancel_flag`** | 跨线程原子取消位 | `set_release` / `load_acquire` / `clear_seq(seq_cst)` | 无任何 OS 锁 | 全路径安全（无锁） |

1. **反向加锁消除：** 任何路径持锁周期为单叶锁，**两把业务锁永不交叠持有**（`Claim (cache_mutex) -> Unlock -> Acquire Gate (zip_gate_mutex) -> Unlock -> ZIP L4 -> Release Gate (zip_gate_mutex) -> Unlock -> Commit (cache_mutex) -> Unlock`）。
2. **错误/取消释锁收尾：** 进入切片等待遇到取消/deadline 超时时，当前仍持有锁，依次退出唤醒态、精准清理己有 `waiter`/`(cache_key, start_epoch)`/`budget` 并**解锁**后返错；仅在罕见原生底层系统调用 `ARCX_PLAT_WAIT_ERROR`（情形 B）下按致命内部错中止，不虚构跨平台一定持锁。
3. **Teardown 排空边界：** 销毁同步原语前必须先在锁内广播退出并确认 `waiters == 0 && active == 0 && in_flight == 0 && busy == 0` 后方可调用 `arcx_plat_cond_destroy` / `arcx_plat_mutex_destroy`。
