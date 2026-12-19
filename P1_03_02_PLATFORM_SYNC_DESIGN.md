# ARCX `P1-03-02` 跨平台同步原语设计规范（Platform Sync Abstraction — 第三轮最终收口版）

- **状态：** `PROPOSED_FOR_PREREQUISITE_REVIEW`（**仅设计文档修订，本轮不实现 Mutex / Condition Variable C 代码，不修改任何 `.c`/`.h` 源码，维持 30/30 导出符号与 `ARCX_API_FROZEN == 0`**）
- **目标分支：** `phase1-p1-03-02-prerequisites`（第三轮收口基于 `0379717a6c4c3eb914da6273bce5af09b045eb08` / Run [`50417606260`](https://github.com/xiaokanchengyang/arcx/actions/runs/50417606260) `8/8 PASS`）
- **归属层：** 内部平台适配层 `src/libarcx/platform/platform.h`、`platform_posix.c`、`platform_win32.c`（**严禁被 `include/arcx/` 任何公共头包含，严禁暴露 OS 原语类型至公共 ABI**）
- **服务目标：** 为未来 `P1-03-02` Backend Manager 的 **Single-Flight**、`<= 32 MiB` 全局协作预算池、`arcx_zip_probe_gate`、内部 cache/`in_flight` 协调及 `Coordinator Poisoned` 致命故障隔离提供可跨平台审计的同步基础（彻底取代禁止使用的 `pthread_barrier_t`）。

---

## 1. 设计目标、原生存储策略与选型依据

### 1.1 直接原生存储（废弃 `void *opaque_ptr`）
1. 在**严格私有**的内部头文件 [`src/libarcx/platform/platform.h`](src/libarcx/platform/platform.h) 中，于 `#if defined(_WIN32)` 分支引入 `#ifndef WIN32_LEAN_AND_MEAN` + `<windows.h>`，于 `#else` 分支引入 `<pthread.h>`；
2. 直接在结构体内存储原生类型 **`SRWLOCK native;` / `CONDITION_VARIABLE native;`**（Win32）与 **`pthread_mutex_t native;` / `pthread_cond_t native;`**（POSIX），彻底消除 C11 `6.5p7` 严格别名与对齐失配风险，并在构建期以 `_Static_assert`（C11）补充结构语义核验；
3. **公共头隔离门禁：** `include/arcx/*.h` 永远不得 `#include "platform/platform.h"` 或 `<windows.h>` / `<pthread.h>`；所有公共构建与消费者继续通过导出表及独立 `-std=c11`/`-std=c++17` 消费者校验（`T-SYNC-12`）。

### 1.2 平台选型对照（绝不隐藏真实平台差异）
- **POSIX：** `pthread_mutex_t`（显式 `PTHREAD_MUTEX_NORMAL` 属性）+ `pthread_cond_t`（强制绑定 `CLOCK_MONOTONIC`）；
- **Windows：** `SRWLOCK` + `CONDITION_VARIABLE`（自 Windows Vista 原生内建、零内核句柄泄漏、严格非递归、支持 `SleepConditionVariableSRW`；**无 OS destroy syscall**，且**不得依赖未保证的内存布局或将 `memset()` 原始清零作为通用销毁手段**，详见 §3.3）。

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
    uint8_t initialized; /* Caller must zero-init ({0}) before first init */
} arcx_plat_mutex;

typedef struct arcx_plat_cond {
#if defined(_WIN32)
    CONDITION_VARIABLE native;
#else
    pthread_cond_t native;
#endif
    uint8_t initialized; /* Caller must zero-init ({0}) before first init */
} arcx_plat_cond;

/* Init return postcondition invariant:
 *   0  -> success (obj->initialized == 1; caller owns destroy responsibility)
 *  -1  -> clean failure or clean rollback (obj == NULL or obj->initialized == 0; NO destroy needed)
 *  -2  -> native object STILL LIVE (already initialized, or attr_destroy+rollback failed;
 *         obj->initialized == 1 preserved; caller MUST attempt destroy or quarantine!) */
#define ARCX_PLAT_INIT_OK                         0
#define ARCX_PLAT_INIT_ERR_CLEAN                 (-1)
#define ARCX_PLAT_INIT_ERR_LIVE_ROLLBACK_FAILED  (-2)

typedef enum arcx_plat_wait_result {
    ARCX_PLAT_WAIT_SIGNALED       =  0, /* Woken by signal/broadcast; mutex 100% RE-ACQUIRED */
    ARCX_PLAT_WAIT_TIMEOUT        =  1, /* Timed out; mutex 100% RE-ACQUIRED */
    ARCX_PLAT_WAIT_ERROR_PRECHECK = -1, /* Pre-wait arg/range/clock failure; OS wait NOT called; mutex STILL HELD */
    ARCX_PLAT_WAIT_ERROR_NATIVE   = -2  /* Native OS wait returned non-timeout system error; mutex ownership INDETERMINATE */
} arcx_plat_wait_result;

int arcx_plat_mutex_init(arcx_plat_mutex *m);
int arcx_plat_mutex_destroy(arcx_plat_mutex *m);
int arcx_plat_mutex_is_initialized(const arcx_plat_mutex *m);
int arcx_plat_mutex_lock(arcx_plat_mutex *m);
int arcx_plat_mutex_unlock(arcx_plat_mutex *m);

int arcx_plat_cond_init(arcx_plat_cond *c);
int arcx_plat_cond_destroy(arcx_plat_cond *c);
int arcx_plat_cond_is_initialized(const arcx_plat_cond *c);
arcx_plat_wait_result arcx_plat_cond_wait(arcx_plat_cond *c, arcx_plat_mutex *m);
arcx_plat_wait_result arcx_plat_cond_timedwait_ms(
    arcx_plat_cond *c,
    arcx_plat_mutex *m,
    uint32_t timeout_ms
);
int arcx_plat_cond_signal(arcx_plat_cond *c);
int arcx_plat_cond_broadcast(arcx_plat_cond *c);
```

### 2.1 POSIX `pthread_*` 错误返回与唯一 TLS 错误传递规则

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
  - **POSIX 前置参数校验失败**（如 `NULL`、未初始化、重复初始化、`timeout_ms > 60000u`）：显式置 **`errno = EINVAL;`** 后返回 `-1` / `-2`（已活对象拒重复初始化） / `ARCX_PLAT_WAIT_ERROR_PRECHECK (-1)`；
  - **Win32 前置参数校验失败**：显式调用 **`SetLastError(ERROR_INVALID_PARAMETER);`** 后返回对应错误码。
- **规则 2（POSIX `pthread_*` 显式写回 `errno`）：** 在 `platform_posix.c` 中，凡调用任一上述 `pthread_*` 函数得到非 `0` 返回值 `int rc != 0`：
  - 若 `pthread_cond_timedwait` 返回 `rc == ETIMEDOUT` -> 置 `errno = 0;` 并走正常 `ARCX_PLAT_WAIT_TIMEOUT`，不进错误采集路径；
  - 其余**任何** `rc != 0` 失败分支 -> 封装层在清理（如销毁栈 `attr` 或尝试回滚）前保存 `int saved_rc = rc;`，在全部清理完成后显式写回 `errno`（详见 §3.2 回滚状态表对 `saved_rc` 与 `rc_destroy` 的精确约定）。
- **规则 3（`clock_gettime` 在 `timedwait_ms` 前清 `errno`）：** `errno = 0;` 后再调用 `clock_gettime(CLOCK_MONOTONIC, &now)`，非 `0` 则立即返回 `ARCX_PLAT_WAIT_ERROR_PRECHECK (-1)`（若平台极端情况返非 0 且未置 `errno`，兜底置 `errno = EIO`）；`time_t` 加法溢出置 `errno = EOVERFLOW` 返 `ARCX_PLAT_WAIT_ERROR_PRECHECK (-1)`。
- **规则 4（Win32 失败隔离）：** 调用 `SleepConditionVariableSRW` 前执行 `SetLastError(ERROR_SUCCESS);`；返回 `FALSE` 时读取 `DWORD err = GetLastError();`：仅当 `err == ERROR_TIMEOUT` 返回 `ARCX_PLAT_WAIT_TIMEOUT`，其余任意非超时返回保留/恢复 `err`（若意外为 `0` 则兜底 `ERROR_GEN_FAILURE`）并返回 **`ARCX_PLAT_WAIT_ERROR_NATIVE (-2)`**。
- **规则 5（调用方读取铁律）：** 上层在收到错误返回后**必须在执行任何其他系统/库调用前**立刻调用 `arcx_plat_capture_os_error(&dom, &os_code)`，保证采集到的 `errno` 与 `GetLastError()` 绝对真实非过期。

---

## 3. 初始化、属性销毁回滚与销毁生命周期（POSIX & Windows 分层严格规范）

### 3.1 POSIX 属性销毁失败时的回滚语义与状态转换（第 2 项强制修订）

逐项核对 `pthread_mutexattr_destroy`、`pthread_condattr_destroy`、`pthread_mutex_init` 与 `pthread_cond_init` 的全路径状态转换铁律：
1. **入口守卫：** 若 `obj == NULL`，写 `errno = EINVAL`，返回 `-1`（无对象可销毁）。若 `obj->initialized != 0`（调用者向已存活对象重复调 `init`），**严禁覆盖既有 `native`**，写 `errno = EINVAL`，返回 **`-2` (`ARCX_PLAT_INIT_ERR_LIVE_ROLLBACK_FAILED`)** 并保持 `obj->initialized == 1`（表明对象仍处于已初始化活态）。
2. **`attr_init` / `attr_settype` / `attr_setclock` / `pthread_*_init` 失败（原生对象尚未创建）：**
   - 先保存失败函数返回的 `saved_rc = rc`；
   - 若栈上局部 `attr` 已创建，调用 `(void)pthread_*attr_destroy(&attr)`（无论 `attr_destroy` 返回何值，由于**原生对象尚未成功创建**，`obj->initialized` 始终保持 `0` 且 `attr` 为栈变量不造成句柄级协调状态污染）；
   - 显式置 `errno = saved_rc` 并返回 **`-1`（`ARCX_PLAT_INIT_ERR_CLEAN`）**，保证 `obj->initialized == 0`，调用者无需销毁。
3. **关键边界：`pthread_mutex_init` 或 `pthread_cond_init` 返回 `0`（成功），但随后的 `pthread_mutexattr_destroy` / `pthread_condattr_destroy` 返回 `rc_ad != 0`：**
   - **铁律 A：** 一旦 `pthread_*_init(&obj->native, &attr) == 0`，**立即置 `obj->initialized = 1`**（此时原生对象已是 OS 真实存活对象，**绝不允许在未确认原生对象被销毁前将 `initialized` 置为 `0`**！）；
   - **铁律 B（确认回滚机制）：** 保存 `saved_attr_err = rc_ad`，随后调用 **`int rc_del = pthread_*_destroy(&obj->native)`** 执行回滚销毁：
     - **回滚成功（`rc_del == 0`）：** **仅此时**确认原生对象已彻底回收，清 **`obj->initialized = 0`**，恢复 `errno = saved_attr_err`，返回 **`-1` (`ARCX_PLAT_INIT_ERR_CLEAN`)**。调用者明确得知回滚已完成、对象 `initialized == 0`，**无需再调 `destroy()`**；
     - **回滚失败（`rc_del != 0`，如 `EBUSY`）：** **严禁清零 `initialized`！必须保留 `obj->initialized = 1` 真实活状态**，显式置 `errno = rc_del`（保留阻断销毁的真实原因）并返回 **`-2` (`ARCX_PLAT_INIT_ERR_LIVE_ROLLBACK_FAILED`)**。调用者通过返回值 **`-2`** 以及 **`arcx_plat_*_is_initialized(obj) == 1`** 双向确证：**失败返回后该对象依然持有未回收的原生对象，必须尝试后续 `destroy()` 或由 Coordinator 拒绝销毁/隔离**！

#### POSIX Mutex / Condition 初始化与回滚状态转换图

```mermaid
stateDiagram-v2
    [*] --> UNINIT: "obj = {0}, initialized = 0"
    UNINIT --> ATTR_CREATED: "pthread_*attr_init() == 0"
    UNINIT --> INIT_FAIL_CLEAN: "NULL / attr_init != 0 -> return -1 (init=0)"

    ATTR_CREATED --> ATTR_CONFIGURED: "settype(NORMAL) / setclock(MONOTONIC) == 0"
    ATTR_CREATED --> ROLLBACK_ATTR_ONLY: "settype / setclock != 0 -> cleanup attr -> return -1 (init=0)"

    ATTR_CONFIGURED --> NATIVE_LIVE: "pthread_*_init(&obj->native, &attr) == 0 [SET initialized=1]"
    ATTR_CONFIGURED --> ROLLBACK_ATTR_ONLY: "pthread_*_init != 0 -> cleanup attr -> return -1 (init=0)"

    NATIVE_LIVE --> READY: "pthread_*attr_destroy(&attr) == 0 -> return 0 (init=1)"
    NATIVE_LIVE --> ROLLBACK_NATIVE: "pthread_*attr_destroy != 0 (saved_rc)"

    ROLLBACK_NATIVE --> INIT_FAIL_CLEAN: "pthread_*_destroy(&native) == 0 [SET initialized=0, errno=saved_rc] -> return -1"
    ROLLBACK_NATIVE --> LIVE_ROLLBACK_FAILED: "pthread_*_destroy != 0 [KEEP initialized=1, errno=rc_del] -> return -2"

    READY --> UNINIT: "destroy() confirmed rc == 0 [SET initialized=0]"
    READY --> READY: "destroy() rc != 0 (EBUSY) [KEEP initialized=1] -> return -1"
```

#### POSIX Mutex & Condition 初始化全路径状态转换表

| 阶段 / 触发事件 | 前态 `initialized` | 动作与清理流程 | 终态 `initialized` | 函数返回值 & `errno` | 调用者后续销毁要求 |
|---|---|---|---|---|---|
| `obj == NULL` | N/A | 不写指针 | N/A | `-1` (`errno = EINVAL`) | **无需销毁** |
| `obj->initialized != 0` 调 `init` | `1` | 拒绝覆盖既有对象 | **`1`（不变）** | `-2` (`errno = EINVAL`) | **仍由原持有流程负责销毁** |
| `pthread_*attr_init` 失败 (`rc`) | `0` | 无 `attr` 可销 | **`0`** | `-1` (`errno = rc`) | **无需销毁** |
| `settype` / `setclock` 失败 (`rc`) | `0` | `(void)pthread_*attr_destroy(&attr)` | **`0`** | `-1` (`errno = rc`) | **无需销毁** |
| `pthread_*_init` 失败 (`rc`) | `0` | `(void)pthread_*attr_destroy(&attr)` | **`0`** | `-1` (`errno = rc`) | **无需销毁** |
| `pthread_*_init == 0` 且 `attr_destroy == 0` | `0` -> `1` | 初始化完整落成 | **`1`** | `0` | **生命周期结束时必须调 `destroy`** |
| `pthread_*_init == 0` 但 `attr_destroy` 失败 (`rc_ad`) -> **回滚 `destroy == 0`** | `0` -> `1` -> `0` | 确认 `pthread_*_destroy == 0` 后清零标志 | **`0`** | `-1` (`errno = rc_ad`) | **已确认回收，无需再销毁** |
| `pthread_*_init == 0` 但 `attr_destroy` 失败 (`rc_ad`) -> **回滚 `destroy` 失败 (`rc_del`)** | `0` -> `1` | **严禁清零！** 保留原生存活状态 | **`1`** | `-2` (`errno = rc_del`) | **仍存活！需在解除占用后调 `destroy` 或隔离** |

### 3.2 Mutex 与 Condition Variable 跨平台契约表（Unlock 前置条件 & POSIX 销毁语义）

| 维度 | POSIX (`pthread_mutex_t` / `pthread_cond_t`) | Windows (`SRWLOCK` / `CONDITION_VARIABLE`) | 统一设计契约（Release 默认） |
|---|---|---|---|
| **Mutex 锁类型** | `PTHREAD_MUTEX_NORMAL`（通过 `mutexattr` 初始化） | 原生排他 `SRWLOCK` | **严格非递归**；同一线程重复 `lock` 导致死锁（UB） |
| **Mutex `unlock()` 契约** | `PTHREAD_MUTEX_NORMAL` 未持有或已解锁调用 `unlock` 按 POSIX.1-2017 为 **UB** | `ReleaseSRWLockExclusive` 返回 `void`，未持有释放为 **UB / 崩溃** | **调用 `unlock` 前锁必须正由当前线程独占持有且 `Lock/Unlock` 严格 `1:1` 配对**；仅 `m == NULL || !m->initialized` 返回 `-1`。*(Debug 专项另设 `ARCX_DEBUG_SYNC`)* |
| **Normal Destroy 生命周期** | 校验 `obj != NULL && obj->initialized == 1`；调 `rc = pthread_*_destroy(&obj->native)`：<br>• `rc == 0` -> **仅此时清 `initialized = 0`** 返 `0`；<br>• `rc != 0` (`EBUSY`) -> **保留 `initialized = 1`**，`errno = rc` 返 `-1` | 见 **§3.3**（无 OS destroy syscall；确认全部使用者/等待者退出后仅清 `initialized = 0`，**禁止依赖 `memset` 原始清零**） | **只有确认可安全终结后才清 `initialized = 0`**；销毁失败保留真实状态；Cond 销毁前必先持锁确认零等待者 |

### 3.3 Windows 原生同步对象（`SRWLOCK` / `CONDITION_VARIABLE`）生命周期策略（第 3 项强制修订）

1. **无 Win32 Destroy Syscall 语义：** Windows `SRWLOCK` 与 `CONDITION_VARIABLE` 不分配内核句柄或堆对象，系统 API 中不存在 `DestroySRWLock` 或 `DestroyConditionVariable`，亦无操作系统层 `EBUSY` 探测返回；其合法销毁依赖调用方/Coordinator 排空协议保证。
2. **禁止依赖未保证内存布局与 `memset()` 原始清零：**
   - Microsoft SDK 对 `SRWLOCK` 和 `CONDITION_VARIABLE` 的内部字节含义（如指针高位等待链表/锁标志位）视为**不透明实现细节**；
   - **严禁**在通用 `arcx_plat_mutex_destroy()` / `arcx_plat_cond_destroy()` 中将 **`memset(&m->native, 0, sizeof(m->native))`** 或 **`memset(&c->native, 0, sizeof(c->native))`** 作为销毁的必要或常规步骤；**不得**假设全零字节等价于“已安全销毁”。
3. **退出前门禁与包装标记清理：**
   - **只有在确认所有使用者（lock holders）与所有等待者（cond waiters）已经完全退出**（Normal Teardown：`in_flight == 0 && waiters == 0 && active == 0`；**注意 `POISONED` 状态下不允许假定已退出，禁止常规清标记销毁**）之后，Windows `arcx_plat_mutex_destroy()` / `arcx_plat_cond_destroy()` 才验证 `obj != NULL && obj->initialized == 1` 并将包装生命周期标记 **`obj->initialized = 0`** 返 `0`（不触碰 `obj->native` 内部字节）。
4. **重新初始化强制规则：**
   - 任何时候若包装对象从 `initialized == 0` 重新初始化（哪怕内存刚刚分配或刚被逻辑 destroy），**必须**显式调用 Microsoft 官方初始化原语 **`InitializeSRWLock(&m->native)`** 或 **`InitializeConditionVariable(&c->native)`**，之后再置 `initialized = 1`，绝不跳过官方原语或用零填充替代初始化。

---

## 4. Timed Wait 边界、`wait` / `timedwait_ms` 全路径锁所有权与 Coordinator `POISONED` 策略（第 1 项强制修订）

### 4.1 Timed Wait 固定边界（`arcx_plat_cond_timedwait_ms` vs `arcx_plat_cond_wait`）
- **`arcx_plat_cond_timedwait_ms(c, m, timeout_ms)`：**
  1. `c == NULL || m == NULL || !c->initialized || !m->initialized` -> `errno = EINVAL` / `SetLastError(ERROR_INVALID_PARAMETER)`，直接返回 **`ARCX_PLAT_WAIT_ERROR_PRECHECK (-1)`**（未调 OS wait）；
  2. **`timeout_ms > 60000u`（显式涵盖 `UINT32_MAX`）：一律入口参数错误拒绝！** 设 `errno = EINVAL` / `SetLastError(ERROR_INVALID_PARAMETER)`，直接返回 **`ARCX_PLAT_WAIT_ERROR_PRECHECK (-1)`**，**绝不钳制、绝不静默截断、绝不将 `UINT32_MAX` (`INFINITE`) 传给 Windows `SleepConditionVariableSRW`**；
  3. **`timeout_ms == 0u`**：立即超时检查（POSIX `abs = now` 调 `pthread_cond_timedwait`；Win32 传 `dwMilliseconds = 0u`）；
  4. **`1u <= timeout_ms <= 60000u`**：POSIX 使用 `CLOCK_MONOTONIC` + `time_t` 溢出防护计算绝对截止时间；Win32 传相对 `dwMilliseconds = timeout_ms`。
- **`arcx_plat_cond_wait(c, m)`：**
  - 仅用于确知有明确协议唤醒边界的内部无超时等待（正常业务 Single-Flight / BudgetPool / ZIP Gate 等待取消与超时均统一使用 `timedwait_ms` 切片，**避免无限等待阻塞取消**）；入口校验失败同返 **`ARCX_PLAT_WAIT_ERROR_PRECHECK (-1)`**，若进入原生 `pthread_cond_wait` / `SleepConditionVariableSRW(..., INFINITE, 0)` 后返回非 `0` / `FALSE` 统一定性为 **`ARCX_PLAT_WAIT_ERROR_NATIVE (-2)`**。

### 4.2 `arcx_plat_cond_wait()` 与 `arcx_plat_cond_timedwait_ms()` 五路径所有权契约总表

| 路径分类 | 适用函数 | 触发条件与 OS 错误处理 | 是否进入原生 OS Wait | 返回值 | 返回后 Mutex 所有权契约 | 调用方合法恢复动作 |
|---|---|---|---|---|---|---|
| **1. 调用前参数校验失败** | `cond_wait`、`cond_timedwait_ms` | `c/m` 为 `NULL` 或 `!initialized`，或 `timeout_ms > 60000u`（含 `UINT32_MAX`） | **否**（未释锁） | **`ARCX_PLAT_WAIT_ERROR_PRECHECK (-1)`** | **明确保持 HELD（100% 仍由当前线程持有）** | 保持正常持锁清理己有临时状态后调用 `unlock(m)` 返错；**不触发 `POISONED`** |
| **2. 单调时钟读取 / 溢出失败** | 仅 `cond_timedwait_ms` (POSIX) | `clock_gettime(CLOCK_MONOTONIC)` 非 `0` 或 `time_t` 加法溢出 | **否**（未释锁） | **`ARCX_PLAT_WAIT_ERROR_PRECHECK (-1)`** | **明确保持 HELD（100% 仍由当前线程持有）** | 因从未进入原生 OS 等待，安全撤销己有 `in_flight`/预算/等待者计并正常 `unlock(m)` 返 `ARCX_ERR_INTERNAL`；**不触发 `POISONED`** |
| **3. 正常唤醒（`SIGNALED`）** | `cond_wait`、`cond_timedwait_ms` | POSIX `rc == 0`；Win32 `SleepConditionVariableSRW == TRUE` | 是 | **`ARCX_PLAT_WAIT_SIGNALED (0)`** | **明确 RE-ACQUIRED（100% 重新持有）** | 持锁立即首先检查原子 `coord_state`：若正常则重检 `while (!pred)`；若已 `POISONED` 则见 §4.3 终止 |
| **4. 有限等待超时（`TIMEOUT`）** | 仅 `cond_timedwait_ms` | POSIX `rc == ETIMEDOUT`；Win32 `FALSE && err == ERROR_TIMEOUT` | 是 | **`ARCX_PLAT_WAIT_TIMEOUT (1)`** | **明确 RE-ACQUIRED（100% 重新持有）** | 持锁立即首先检查 `coord_state` 与 `arcx_context_check_checkpoint()`，安全推进或取消回滚后 `unlock(m)` |
| **5. 原生 OS Wait 系统错误** | `cond_wait`、`cond_timedwait_ms` | POSIX `rc != 0 && rc != ETIMEDOUT`（非超时错如 `EINVAL`/`EPERM`）；Win32 `FALSE && err != ERROR_TIMEOUT` | **是** | **`ARCX_PLAT_WAIT_ERROR_NATIVE (-2)`** | **跨平台未保证 / 不确定（`INDETERMINATE`）** | **严禁调用 `unlock(m)` 或读写锁保护区数据！立即采集 OS 错误，原子跃迁 Coordinator 至不可恢复 `POISONED` 状态（见 §4.3）** |

### 4.3 Coordinator `POISONED` 不可恢复状态机与隔离恢复策略

当协调器（包含 `cache_mutex` + `probe_cond` 与 `zip_gate_mutex` + `zip_gate_cond` 及关联共享表）在任意线程观察到 **`ARCX_PLAT_WAIT_ERROR_NATIVE (-2)`** 时，由于 `cache_mutex` 或 `zip_gate_mutex` 的所有权处于 `INDETERMINATE`（POSIX 下可能仍被错误线程锁住或处于异常状态；Win32 下 `SleepConditionVariableSRW` 未对任意系统失败给出等价重获取保证，盲目 `ReleaseSRWLockExclusive` 属 UB/崩溃），**绝不允许仅“返回一个错误码后继续让 Coordinator 服务或简单销毁”。**

```mermaid
stateDiagram-v2
    [*] --> UNINIT
    UNINIT --> ACTIVE: "All sync objects initialized == 1 (rc == 0)"
    UNINIT --> INIT_QUARANTINED: "Any init returns -2 (rollback failed)"

    ACTIVE --> DRAINING: "Normal library shutdown begins (shutting_down = 1)"
    ACTIVE --> POISONED: "Any thread observes WAIT_ERROR_NATIVE (-2)"

    DRAINING --> DESTROYED: "Waiters==0 & in_flight==0 -> all cond/mutex destroy == 0"
    DRAINING --> POISONED: "Wait during drain observes WAIT_ERROR_NATIVE (-2) or teardown destroy != 0"

    POISONED --> POISONED: "Irreversible terminal quarantine (NO clear, NO new wait, NO lock, NO cache commit, NO normal destroy)"
    DESTROYED --> UNINIT: "Clean zero-leak lifecycle reset"
```

**Coordinator `POISONED` 强制契约与六项执行规则：**

1. **无锁原子状态变量（`arcx_coord_state`）：**
   - `arcx_backend_coordinator` 内部持有一个独立于任何互斥锁的原子状态变量 `_Atomic int32_t coord_state`（Win32 为 `volatile LONG` + `Interlocked*`），取值：`UNINIT (0)`、`ACTIVE (1)`、`DRAINING (2)`、`POISONED (3)`。
   - **毒化原子触发：** 观察到 `ARCX_PLAT_WAIT_ERROR_NATIVE (-2)` 的线程（Thread X）：
     1. 立刻调用 `arcx_plat_capture_os_error()` 记录真实 OS 错误域/错误码（原子 CAS 首次记录，供诊断）；
     2. 通过原子交换（`atomic_store_explicit(..., ARCX_COORD_POISONED, memory_order_seq_cst)` / `InterlockedExchange`）将 `coord_state` 置为 **`POISONED`**；
     3. **绝对禁区：** Thread X **严禁**再调用 `arcx_plat_mutex_unlock()` 释放所有权不确定的互斥锁，**严禁**请求另一把锁，**严禁**读写 `cache_mutex`/`zip_gate_mutex` 保护的 `in_flight` 表、`active_probe_budget_bytes`、缓存哈希表或 `probe_epoch`；
     4. Thread X 仅释放其**线程私有、非共享**的局部临时对象（本地 `struct archive *`、局部构造中 `report` 草稿），保证 `*out_report = NULL`，写入 `*out_err`（`ARCX_ERR_INTERNAL`，附带 `"coordinator poisoned by native wait failure"` 与捕获的 OS 错误）并返回 `ARCX_STATUS_ERROR`。

2. **Poisoned 后新请求裁决（拒绝服务 — Fail-Closed）：**
   - **不允许任何新请求进入协调器！** 在 `arcx_capability_query_run()` 参数与 `CTX-C1` 检查点后、接触任何互斥锁前，先 `load_acquire(&coord_state)`：
     - 若为 `POISONED`：立刻置 `*out_report = NULL`、填充 `*out_err`（`ARCX_ERR_INTERNAL`）并返回 `ARCX_STATUS_ERROR`，**不加锁、不读/写缓存、不改预算、不发 L1–L4 探针**。
   - *已交付旧快照不受影响：* 毒化发生前早已构造完毕并交付调用方的独立不可变 `arcx_capability_report *` 快照继续可只读访问，并可正常调用 `arcx_capability_report_free()`（因其与 Coordinator 无共享锁交互）。

3. **Poisoned 后再次等待裁决（严格禁止）：**
   - **不允许在 `POISONED` 状态下发起或继续任何 `cond_wait` / `cond_timedwait_ms`！**
   - 所有 `while` 等待循环必须在：a) 进入首次等待前；b) `cond_timedwait_ms` 返回 `SIGNALED` / `TIMEOUT` 后，第一时间核查 `atomic_load_acquire(&coord_state) == ARCX_COORD_POISONED`。一旦发现 `POISONED`，**严禁再次等待**。
   - 正在 `timedwait_ms(..., 5)` 睡眠的其余健康线程（Thread Y）最迟在有限 `<= 5 ms` 切片（+ OS 调度）到期后自行醒来并获知 `POISONED`（不依赖 Thread X 在未持有合法锁状态下冒险动作），彻底防止其余等待线程永久挂死。

4. **`in_flight` 与 `active_probe_budget_bytes` 防错误提交屏障（核心数据完整性保证）：**
   - 毒化状态下某把锁可能仍由故障源永久锁定或数据未处于可信原子断面，因此确立 **Poisoned 账目隔离铁律**：
     - **禁止越过或盲修改：** 未合法持锁线程绝不触碰 `in_flight` 表与 `active_probe_budget_bytes`；
     - **正在锁外执行 L4 的工作线程：** 完成微探针准备调用 `lock(cache_mutex)` 回写之前，必须先读原子 `coord_state`；若为 `POISONED`，**禁止尝试加 `cache_mutex`**（避免死锁在可能已由故障源锁死的 `cache_mutex` 上！）、**直接丢弃本次探针结果（严禁提交至全局缓存，严禁写入 `in_flight` 状态供他线程复用）**、销毁自身私有 `struct archive *`、置 `*out_report = NULL` 并返回 `ARCX_STATUS_ERROR (ARCX_ERR_INTERNAL)`；
     - **因 `SIGNALED` / `TIMEOUT` 合法重持锁唤醒的健康线程：** 醒来后发现 `coord_state == ARCX_COORD_POISONED` 时，**严禁将任何受污染/中止的 `in_flight` 条目当作有效缓存复用或写入缓存**；若所持的是 `zip_gate_mutex` 则清理自己在该门控的 `zip_gate_waiters` 并正常 `unlock(zip_gate_mutex)`，随后**不得**再去申请 `cache_mutex`（直接按 `POISONED` 失败返回 `ARCX_STATUS_ERROR`）；若所持的是 `cache_mutex`，直接正常 `unlock(cache_mutex)` 退出并返 `ARCX_STATUS_ERROR`（绝不提交缓存或放行新探针）；
     - 因此：**`in_flight` 绝不会错误标记为完成/发布，`active_probe_budget_bytes` 不会透支给新请求，全局缓存绝不会写入任何未经协调闭环的脏结果。**

5. **Coordinator 销毁限制与隔离（Teardown Quarantine）：**
   - **禁止对处于 `POISONED` 状态的 Coordinator 执行常规销毁流程！**
   - 原因：POSIX 下若原故障线程可能仍持有锁或内核等待链异常，`pthread_mutex_destroy` / `pthread_cond_destroy` 会返回 `EBUSY` 或触发 UB；Windows 下由于无法确认所有使用者均已安全退出，清理 `initialized = 0` 与重初始化同样违反 §3.3 准则。
   - **销毁限制契约：**
     1. 正常状态 (`ACTIVE -> DRAINING`) 方可等待排空并销毁各原语、回收结构体（若正常排空途中出现 `WAIT_ERROR_NATIVE` 或 `pthread_*_destroy` 返回 `EBUSY`，同样立即升格为 `POISONED`）；
     2. 一旦进入 **`POISONED`**：`teardown` 检测 `coord_state == ARCX_COORD_POISONED` 后**禁止调用 `pthread_mutex_destroy` / `pthread_cond_destroy`、禁止假定锁已释放、禁止释放正被潜在阻塞对象引用的宿主结构体内存（Quarantine until process exit）**；原语交由进程终止时由操作系统统一回收，并在诊断返回中报告 `POISONED`。
     3. *单测多轮隔离说明：* 内部单元测试（`T-SYNC-13` 等）通过实例化独立可注入的 `arcx_backend_coordinator` 局部测试实例演练 `POISONED` 状态机，演练后将毒化的测试同步原语置于隔离清单（不对其调 UB 的 `unlock` 或 `pthread_*_destroy`），从而避免污染后续同一测试进程内其他不相关用例。

---

## 5. 有限切片 Cancel 检查与跨平台实测延迟声明

1. **有限时间片与 Opaque `arcx_context_get_limits()`：**
   - 内部推荐切片常量为 `ARCX_SYNC_CANCEL_SLICE_MS = 5u`（仅推荐轮询切片，非 OS 实时硬 SLA；Windows 受默认约 `15.6 ms` 系统时钟中断与调度影响，必须以 `T-SYNC-10` / `T-BM-13` 实测 `min / p50 / p95 / max` 与 OS 环境为准）。
   - Future Backend Manager 与等待循环**必须**通过栈分配 `arcx_resource_limits limits;` + **`arcx_context_get_limits(ctx, &limits, out_err)`** 读取 `max_elapsed_ms` 与 `max_codec_memory_bytes`（零堆分配），严格遵守 `CTX-C1`（`max_elapsed_ms > 0u` 时 `start_ns == 0u` 立即 fail-closed 返 `ARCX_ERR_INTERNAL`）。
2. **统一 `arcx_plat_atomic_flag_clear_seq` 内存序：**
   - 已核查实码 [`platform_posix.c:63`](src/libarcx/platform/platform_posix.c#L63) 仍为 `memory_order_release`，而 [`platform_win32.c:44`](src/libarcx/platform/platform_win32.c#L44) 使用全栅栏 `InterlockedExchange`；锁定于获批进入 Sync C 实现轮次同步修正为 `memory_order_seq_cst`。

---

## 6. 锁关系表与死锁预防分析（保留 `D-BM-21` 零嵌套铁律）

| 同步对象 | 保护数据结构 | 持锁期间允许操作 | 严禁操作 | 允许嵌套对象 |
|---|---|---|---|---|
| **`cache_mutex` + `probe_cond`** | `arcx_runtime_fingerprint`、`probe_epoch`、固有能力缓存表、`in_flight` `(cache_key, epoch)` 槽位、`active_probe_budget_bytes`、`shutting_down` | 微秒级查表/深拷贝、`in_flight` 登记/精确移除、`probe_cond` 等待 | **严禁持锁执行 L4**、严禁 I/O、**严禁请求 `zip_gate_mutex`**、**`POISONED` 下严禁新获取或盲目 Unlock** | **无**（叶锁） |
| **`zip_gate_mutex` + `zip_gate_cond`** | `zip_gate_busy`、`zip_gate_waiters` | 微秒级置位/读状态、`zip_gate_cond` 等待 | **严禁持锁执行耗时 ZIP L4**、**严禁请求 `cache_mutex`**、**`POISONED` 下严禁盲目 Unlock** | **无**（零嵌套） |
| **`coord_state`（原子无锁）** | `UNINIT`/`ACTIVE`/`DRAINING`/`POISONED` + 首次 `poison_os_err` | `load_acquire` / `store_seq_cst` / `CAS` | 无任何 OS 锁 | 全路径安全（无锁） |
| **`arcx_context.cancel_flag`** | 跨线程原子取消位 | `set_release` / `load_acquire` / `clear_seq(seq_cst)` | 无任何 OS 锁 | 全路径安全（无锁） |
