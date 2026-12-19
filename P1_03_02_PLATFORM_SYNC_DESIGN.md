# ARCX `P1-03-02` 跨平台同步原语设计规范（Platform Sync Abstraction — 第四轮审查修订版）

- **状态：** `PROPOSED_FOR_PREREQUISITE_REVIEW`（**仅设计文档修订，本轮不实现 Mutex / Condition Variable C 代码，不修改任何 `.c`/`.h` 源码，维持 30/30 导出符号与 `ARCX_API_FROZEN == 0`**）
- **目标分支：** `phase1-p1-03-02-prerequisites`（第四轮修订基于 `15e123160f938b371c964d6b62b2da14bd48a7f3`）
- **归属层：** 内部平台适配层 `src/libarcx/platform/platform.h`、`platform_posix.c`、`platform_win32.c`（**严禁被 `include/arcx/` 任何公共头包含，严禁暴露 OS 原语类型至公共 ABI**）
- **服务目标：** 为未来 `P1-03-02` Backend Manager 的 **Single-Flight**、`<= 32 MiB` 全局协作预算池、`arcx_zip_probe_gate`、内部 cache/`in_flight` 协调及 `Coordinator Poisoned` 致命故障隔离提供**可线性化证明、无永久阻塞且可跨平台审计**的同步基础（彻底取代禁止使用的 `pthread_barrier_t`）。

---

## 1. 设计目标、原生存储策略与选型依据

### 1.1 直接原生存储（废弃 `void *opaque_ptr`）
1. 在**严格私有**的内部头文件 [`src/libarcx/platform/platform.h`](src/libarcx/platform/platform.h) 中，于 `#if defined(_WIN32)` 分支引入 `#ifndef WIN32_LEAN_AND_MEAN` + `<windows.h>`，于 `#else` 分支引入 `<pthread.h>`；
2. 直接在结构体内存储原生类型 **`SRWLOCK native;` / `CONDITION_VARIABLE native;`**（Win32）与 **`pthread_mutex_t native;` / `pthread_cond_t native;`**（POSIX），彻底消除 C11 `6.5p7` 严格别名与对齐失配风险，并在构建期以 `_Static_assert`（C11）补充结构语义核验；
3. **公共头隔离门禁：** `include/arcx/*.h` 永远不得 `#include "platform/platform.h"` 或 `<windows.h>` / `<pthread.h>`；所有公共构建与消费者继续通过导出表及独立 `-std=c11`/`-std=c++17` 消费者校验（`T-SYNC-12`）。

### 1.2 平台选型对照（绝不隐藏真实平台差异）
- **POSIX：** `pthread_mutex_t`（显式 `PTHREAD_MUTEX_NORMAL` 属性；支持 `pthread_mutex_trylock`）+ `pthread_cond_t`（强制绑定 `CLOCK_MONOTONIC`）；
- **Windows：** `SRWLOCK`（支持 `TryAcquireSRWLockExclusive`）+ `CONDITION_VARIABLE`（自 Windows Vista 原生内建、零内核句柄泄漏、严格非递归、支持 `SleepConditionVariableSRW`；**无 OS destroy syscall**，且**不得依赖未保证的内存布局或将 `memset()` 原始清零作为通用销毁手段**，详见 §3.3）。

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
 *  -1  -> clean/uninitialized failure (obj == NULL or obj->initialized == 0; NO destroy needed;
 *         see §3.1 for secondary diagnostic when attr_destroy itself fails during pre-init cleanup)
 *  -2  -> native object STILL LIVE (already initialized, or *_init==0 then attr_destroy+rollback failed;
 *         obj->initialized == 1 preserved; caller MUST attempt destroy or quarantine!) */
#define ARCX_PLAT_INIT_OK                         0
#define ARCX_PLAT_INIT_ERR_CLEAN                 (-1)
#define ARCX_PLAT_INIT_ERR_LIVE_ROLLBACK_FAILED  (-2)

typedef enum arcx_plat_trylock_result {
    ARCX_PLAT_TRYLOCK_ACQUIRED =  0, /* Exclusively acquired mutex; caller 100% owns unlock */
    ARCX_PLAT_TRYLOCK_BUSY     =  1, /* Currently held by another owner; caller does NOT hold mutex */
    ARCX_PLAT_TRYLOCK_ERROR    = -1  /* Precheck invalid or native trylock system error; NOT acquired */
} arcx_plat_trylock_result;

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
arcx_plat_trylock_result arcx_plat_mutex_trylock(arcx_plat_mutex *m);
int arcx_plat_mutex_unlock(arcx_plat_mutex *m);

int arcx_plat_cond_init(arcx_plat_cond *c);
int arcx_plat_cond_destroy(arcx_plat_cond *c);
int arcx_plat_cond_is_initialized(const arcx_plat_cond *c);
arcx_plat_wait_result arcx_plat_cond_wait(arcx_plat_cond *c, arcx_plat_mutex *m); /* STRICTLY BANNED in Coordinator paths! */
arcx_plat_wait_result arcx_plat_cond_timedwait_ms(
    arcx_plat_cond *c,
    arcx_plat_mutex *m,
    uint32_t timeout_ms
);
int arcx_plat_cond_signal(arcx_plat_cond *c);
int arcx_plat_cond_broadcast(arcx_plat_cond *c);
void arcx_plat_backoff_sleep_ms(uint32_t ms); /* Yield + bounded sleep (1 ms) for Poison-aware trylock loop */
```

### 2.1 POSIX `pthread_*` 错误返回与唯一 TLS 错误传递规则

**明确标准事实：** 下述全部 POSIX `pthread` 接口**直接以函数 `int` 返回值给出 `0` 或正整数 `errno` 错误码，从不自动设置线程局部 `errno`**；绝对禁止假定它们会修改 `errno`：
1. `pthread_mutexattr_init`
2. `pthread_mutexattr_settype`
3. `pthread_mutex_init`
4. `pthread_mutex_destroy`
5. `pthread_mutex_lock` / `pthread_mutex_trylock`
6. `pthread_mutex_unlock`
7. `pthread_condattr_init`
8. `pthread_condattr_setclock`
9. `pthread_cond_init`
10. `pthread_cond_destroy`
11. `pthread_cond_wait`
12. `pthread_cond_timedwait`
*(注：`pthread_cond_signal` 与 `pthread_cond_broadcast` 同样直接返回 `int` 错误号而不设置 `errno`。)*

**全平台唯一确定错误传递方案（兼容 `arcx_plat_capture_os_error()`）：**
- **规则 1（进入前零过期错误）：** 任何同步封装函数在进入校验或 OS 调用前按需覆盖自身返回路径错误（绝不把前序无关系统调用残留的 `errno`/`GetLastError()` 透传给调用方）：
  - **POSIX 前置参数校验失败**（`NULL`、未初始化、重复初始化、`timeout_ms > 60000u`）：显式置 **`errno = EINVAL;`** 后返回 `-1` / `-2` / `ARCX_PLAT_WAIT_ERROR_PRECHECK (-1)` / `ARCX_PLAT_TRYLOCK_ERROR (-1)`；
  - **Win32 前置参数校验失败**：显式调用 **`SetLastError(ERROR_INVALID_PARAMETER);`** 后返回对应错误码。
- **规则 2（POSIX `pthread_*` 显式写回 `errno`）：**
  - `pthread_mutex_trylock(&m->native)`：返回 `0` -> `ARCX_PLAT_TRYLOCK_ACQUIRED`；返回 `EBUSY` -> 置 `errno = EBUSY`（正常争用路径）返 `ARCX_PLAT_TRYLOCK_BUSY`；其余非 `0` 错误 -> 置 `errno = rc` 返 `ARCX_PLAT_TRYLOCK_ERROR (-1)`；
  - `pthread_cond_timedwait` 返回 `ETIMEDOUT` -> 置 `errno = 0;` 返 `ARCX_PLAT_WAIT_TIMEOUT`；
  - 其余**任何** `rc != 0` 失败分支 -> 保存 `saved_rc = rc`，完成对应清理后按 §3.1 规则写回 `errno`。
- **规则 3（`clock_gettime` 在 `timedwait_ms` 前清 `errno`）：** `errno = 0;` 后再调用 `clock_gettime(CLOCK_MONOTONIC, &now)`，非 `0` 则返 `ARCX_PLAT_WAIT_ERROR_PRECHECK (-1)`（兜底 `errno = EIO`）；`time_t` 加法溢出置 `errno = EOVERFLOW` 返 `ARCX_PLAT_WAIT_ERROR_PRECHECK (-1)`。
- **规则 4（Win32 失败隔离）：** `TryAcquireSRWLockExclusive(&m->native)` 非 0 -> `ACQUIRED`，`0` -> `BUSY`；`SleepConditionVariableSRW` 前执行 `SetLastError(ERROR_SUCCESS);`，返回 `FALSE` 且 `GetLastError() == ERROR_TIMEOUT` -> `TIMEOUT`，其余非超时返回恢复 `err`（零兜底 `ERROR_GEN_FAILURE`）并返 **`ARCX_PLAT_WAIT_ERROR_NATIVE (-2)`**。
- **规则 5（调用方读取铁律）：** 收到错误后立即调用 `arcx_plat_capture_os_error(&dom, &os_code)`，确保采集到的 OS 错误码绝不过期。

---

## 3. 初始化、属性销毁回滚与销毁生命周期（POSIX & Windows 分层严格规范）

### 3.1 POSIX 属性销毁失败时的回滚语义与双重失败隔离（含第四轮 §4 补充审计）

逐项核对 `pthread_mutexattr_destroy`、`pthread_condattr_destroy`、`pthread_mutex_init` 与 `pthread_cond_init`：

1. **入口守卫：** `obj == NULL` -> `errno = EINVAL`，返 `-1`；`obj->initialized != 0`（向已活对象重复调 `init`）-> 严禁覆盖原 `native`，`errno = EINVAL`，返 **`-2`** 并保持 `obj->initialized == 1`。
2. **`*_init == 0` 成功后，`pthread_*attr_destroy` 失败（保留第三轮严格回滚方案）：**
   - `pthread_mutex_init` / `pthread_cond_init` 返回 `0` 时**立即置 `obj->initialized = 1`**（此时原生对象已存活，**绝不允许未确认销毁前清 `0`**）；
   - 若随后 `pthread_*attr_destroy(&attr)` 返回 `rc_ad != 0`：保存 `saved_attr_err = rc_ad`，立刻调用 **`rc_del = pthread_*_destroy(&obj->native)`** 回滚：
     - **回滚 `rc_del == 0`：** 确认原生对象已回收 -> 清 **`obj->initialized = 0`**，置 `errno = saved_attr_err`，返 **`-1`**（调用者无需再销毁）；
     - **回滚 `rc_del != 0`（如 `EBUSY`）：** **保留 `obj->initialized = 1`**（严禁错误清 `0`！），置 `errno = rc_del`，返 **`-2`**（配合 `*_is_initialized(obj) == 1` 双向确证对象仍存活，必须后续销毁或隔离）。
3. **补充审计：主失败（属性配置 / 原生 `*_init` 失败）之后，`pthread_*attr_destroy(&attr)` 本身也失败的“双重失败”处理（第四轮 §4 强制修订）：**
   - **触发条件：** Step 2（`pthread_mutexattr_settype` / `pthread_condattr_setclock`）或 Step 3（`pthread_mutex_init` / `pthread_cond_init`）已失败返回 `saved_primary_rc != 0`，随后在清理栈上局部 `attr` 时，`int rc_ad = pthread_*attr_destroy(&attr)` **自身也返回 `rc_ad != 0`**！
   - **POSIX.1-2017 语义依据：** 依据 IEEE Std 1003.1-2017，若 `pthread_mutexattr_destroy` / `pthread_condattr_destroy` 返回非 `0` 错误（如 `EINVAL` 或实现内部故障），该局部 `attr` 对象的状态被规范定性为**未定义 / 不可用（unspecified / indeterminate）**：
     - 禁止在未重新 `attr_init` 前再次使用该 `attr`；
     - **严禁对其再次重复调用 `pthread_*attr_destroy(&attr)`**（防双重释放 / UB）；
     - 若某些 POSIX 实现内部为 `attr` 挂接了额外资源，则在 `rc_ad != 0` 时该属性资源**未被确认释放**。
   - **强制处理与隔离策略（禁止 `(void)pthread_*attr_destroy(&attr)` 静默忽略并宣称“100% 零泄漏”）：**
     1. **严禁伪造清理结论：** 绝不能简单写 `(void)pthread_*attr_destroy(&attr)` 然后对外宣称“资源已完全清理”；必须显式检查 `int rc_ad = pthread_*attr_destroy(&attr)` 的返回值；
     2. **属性对象状态隔离：** `attr` 严格限定为函数作用域内局部自动变量（绝不逃逸或共享）；发生 `rc_ad != 0` 后，将其定性为 **隔离废弃（`ATTR_INDETERMINATE_ABANDONED`）**，立即离开作用域且禁再调用任何 `pthread_*attr_*` API；
     3. **主对象 `obj` 状态准确保持：** 因主路径 `settype`/`setclock`/`*_init` 已失败，`obj->native` 从未成功创建，故 `obj->initialized` 必须继续准确维持 **`0`**（绝不误置 `1` 诱使调用者对未构造 `obj->native` 调用 `pthread_*_destroy` 产生 UB）；
     4. **双错误上报通道：** 函数保留主错误码 `errno = saved_primary_rc` 并返回 `-1`（对 `obj` 自身无需调用 `destroy`），同时**必须**向内部诊断/审计接口上报次级属性销毁失败（记录 `secondary_attr_destroy_rc = rc_ad` 与隔离事件计数；在 `init` 审计/单元测试中允许断言捕获该二次失败而非掩盖），如实披露潜在属性资源滞留风险。

#### POSIX Mutex / Condition 初始化与双重失败状态转换图

```mermaid
stateDiagram-v2
    [*] --> UNINIT: "obj = {0}, initialized = 0"
    UNINIT --> ATTR_CREATED: "pthread_*attr_init() == 0"
    UNINIT --> INIT_FAIL_CLEAN: "NULL / attr_init != 0 -> return -1 (init=0)"

    ATTR_CREATED --> ATTR_CONFIGURED: "settype(NORMAL) / setclock(MONOTONIC) == 0"
    ATTR_CREATED --> CLEANUP_ATTR_ON_ERR: "settype / setclock != 0 (saved_primary_rc)"

    ATTR_CONFIGURED --> NATIVE_LIVE: "pthread_*_init(&obj->native, &attr) == 0 [SET initialized=1]"
    ATTR_CONFIGURED --> CLEANUP_ATTR_ON_ERR: "pthread_*_init != 0 (saved_primary_rc)"

    CLEANUP_ATTR_ON_ERR --> INIT_FAIL_CLEAN: "pthread_*attr_destroy == 0 -> return -1 (init=0, attr freed)"
    CLEANUP_ATTR_ON_ERR --> INIT_FAIL_ATTR_LEAK_ISOLATED: "pthread_*attr_destroy != 0 (rc_ad) -> report secondary err, abandon attr (NO retry), keep init=0, return -1"

    NATIVE_LIVE --> READY: "pthread_*attr_destroy(&attr) == 0 -> return 0 (init=1)"
    NATIVE_LIVE --> ROLLBACK_NATIVE: "pthread_*attr_destroy != 0 (saved_attr_err)"

    ROLLBACK_NATIVE --> INIT_FAIL_CLEAN: "pthread_*_destroy(&native) == 0 [SET initialized=0, errno=saved_attr_err] -> return -1"
    ROLLBACK_NATIVE --> LIVE_ROLLBACK_FAILED: "pthread_*_destroy != 0 [KEEP initialized=1, errno=rc_del] -> return -2"

    READY --> UNINIT: "destroy() confirmed rc == 0 [SET initialized=0]"
    READY --> READY: "destroy() rc != 0 (EBUSY) [KEEP initialized=1] -> return -1"
```

#### POSIX 初始化与回滚全路径状态转换表（含双重失败分支）

| 阶段 / 触发事件 | 前态 `initialized` | 动作、属性处置与清理结论 | 终态 `initialized` | 返回值 & `errno` / 诊断 | 调用者对 `obj` 后续要求 |
|---|---|---|---|---|---|
| `obj == NULL` / 重复 `init` | N/A / `1` | 拒写，不覆既有 `native` | N/A / **`1`** | `-1` / **`-2`** (`EINVAL`) | 无需 / 原主流程负责销毁 |
| `pthread_*attr_init` 失败 | `0` | 无 `attr` 创建 | **`0`** | `-1` (`errno = rc`) | **无需销毁** |
| `settype`/`setclock`/`*_init` 失败 -> `attr_destroy == 0` | `0` | 确认局部 `attr` 释放干净 | **`0`** | `-1` (`errno = saved_primary_rc`) | **无需销毁** |
| `settype`/`setclock`/`*_init` 失败 -> **`attr_destroy != 0`（双重失败）** | `0` | **`attr` 状态不确定 -> 隔离废弃禁二次销毁；禁止宣称完全清理！** | **`0`** | `-1` (`errno = saved_primary_rc` + **次级诊断记录 `rc_ad`**) | **对 `obj` 无需调 `destroy`（`native` 未建），但须诚实记录属性滞留告警** |
| `*_init == 0` 且 `attr_destroy == 0` | `0` -> `1` | 完整成功 | **`1`** | `0` | **用完必须调 `destroy`** |
| `*_init == 0` 但 `attr_destroy` 失败 -> **回滚 `destroy == 0`** | `0` -> `1` -> `0` | 确认 `pthread_*_destroy == 0` | **`0`** | `-1` (`errno = saved_attr_err`) | **已确认回收，无需销毁** |
| `*_init == 0` 但 `attr_destroy` 失败 -> **回滚 `destroy != 0`** | `0` -> `1` | **严禁清零！保留真实活状态** | **`1`** | `-2` (`errno = rc_del`) | **仍存活！需解除占用后销毁或隔离** |

### 3.2 Mutex 与 Condition Variable 跨平台契约摘要（Unlock 硬前置条件 & POSIX 销毁语义）

| 维度 | POSIX (`pthread_mutex_t` / `pthread_cond_t`) | Windows (`SRWLOCK` / `CONDITION_VARIABLE`) | 统一契约 |
|---|---|---|---|
| **Mutex 锁类型 & `trylock`** | `PTHREAD_MUTEX_NORMAL` + `pthread_mutex_trylock` | 原生排他 `SRWLOCK` + `TryAcquireSRWLockExclusive` | 严格非递归；支持无阻塞试探加锁 |
| **Mutex `unlock()`** | `PTHREAD_MUTEX_NORMAL` 未持有解锁为 **UB** | `ReleaseSRWLockExclusive` 返回 `void`，未持有释放为 **UB** | **调用方硬前置条件（当前线程独占持有且 1:1 配对）**；`NULL`/`!initialized` 返 `-1` |
| **Normal Destroy** | 先调 `rc = pthread_*_destroy`：`rc == 0` 方清 `initialized = 0`；`EBUSY` 保留 `1` 返 `-1` | 见 **§3.3**（无 syscall；零 `memset`；仅清 `initialized = 0`） | 销毁失败保留真实状态；`POISONED` 禁常规销毁 |

### 3.3 Windows 原生同步对象（`SRWLOCK` / `CONDITION_VARIABLE`）生命周期策略

1. **无 Win32 Destroy Syscall：** Windows `SRWLOCK` / `CONDITION_VARIABLE` 无内核句柄、无 `Destroy*` API，亦无系统级 `EBUSY` 探测。
2. **禁止依赖未保证内存布局与 `memset()` 原始清零：** Microsoft SDK 视内部位域为不透明实现细节；**严禁**在通用 `destroy` 中调用 `memset(&m->native, 0, ...)` / `memset(&c->native, 0, ...)` 作为销毁步骤，亦不得假设全零等于安全销毁。
3. **退出前门禁与标记清理：** 仅当确认所有使用者和等待者已完全退出（正常排空 `in_flight == 0 && waiters == 0 && active == 0`；`POISONED` 下禁止）后，Win32 `destroy` 仅置 `initialized = 0` 返 `0`，不触碰 `native` 字节。
4. **重新初始化强制规则：** 从 `initialized == 0` 再次初始化时**必须**显式调用 **`InitializeSRWLock(&m->native)`** / **`InitializeConditionVariable(&c->native)`**，再置 `initialized = 1`。

---

## 4. 消除 TOCTOU 竞态：Poison-Aware 锁获取、线性化证明与 Wait 全路径审计（第四轮 §1–§2 核心修正）

### 4.1 原先 TOCTOU 竞态根因分析

原三轮方案在入口与 L4 后提交阶段先执行 `atomic_load(coord_state) == ACTIVE`，再调用普通阻塞式 `arcx_plat_mutex_lock(&cache_mutex)`。两者非原子，导致以下致命交错：
1. **入口锁 TOCTOU（场景 A）：** Thread A 读取 `coord_state == ACTIVE`，暂停于调用 `mutex_lock` 前 -> Thread B 在 `cond_timedwait_ms` 返回 `ARCX_PLAT_WAIT_ERROR_NATIVE (-2)`（锁 `INDETERMINATE`，**可能仍处于已锁/损坏状态且 Thread B 被禁止 `unlock`**），随即原子将 `coord_state` 置为 `POISONED` -> Thread A 恢复并进入普通阻塞式 `arcx_plat_mutex_lock(&cache_mutex)` -> **若该互斥锁仍由 Thread B 持有，Thread A 永久死等，永远无法读到已经变更为 `POISONED` 的状态！**
2. **L4 后缓存提交 TOCTOU（场景 B）：** Thread A 在无锁状态完成 L4 微探针，读 `coord_state == ACTIVE` 后暂停于重获取 `cache_mutex` 前（或进入临界区准备提交全局缓存前）-> Thread B 触发 `NATIVE` 错误并置 `coord_state = POISONED` -> Thread A 恢复后若走阻塞 `lock`，要么永久卡死，要么在状态已毒化时继续向全局缓存或 `in_flight` 提交失效/不完整账目。

### 4.2 选定方案：Poison-Aware Mutex 获取原语（`trylock` + 状态重检 + 有界退避）

针对 Coordinator 的 `cache_mutex` 与 `zip_gate_mutex`，**彻底禁止直接调用无边界阻塞式 `arcx_plat_mutex_lock()`**，统一替换为内部辅助函数 **`arcx_coord_mutex_lock_or_poison(coord, mutex, opt_ctx)`**：

```c
/* Pseudocode in internal coordinator — NEVER blocks permanently on poisoned mutex */
arcx_coord_lock_status arcx_coord_mutex_lock_or_poison(
    arcx_backend_coordinator *coord,
    arcx_plat_mutex *mutex,
    arcx_context *opt_ctx /* Optional; NULL during shutdown/no-ctx paths */
) {
    uint32_t spin_iter = 0;
    for (;;) {
        /* Step 1: Pre-trylock poisoned barrier */
        int32_t s = atomic_load_explicit(&coord->coord_state, memory_order_acquire);
        if (s == ARCX_COORD_POISONED) {
            return ARCX_COORD_LOCK_POISONED;
        }
        /* Optional deadline/cancel check via ctx during contention */
        if (opt_ctx != NULL && checkpoint_cancelled_or_timeout(opt_ctx)) {
            return ARCX_COORD_LOCK_CTX_ABORT;
        }

        /* Step 2: Non-blocking trylock (pthread_mutex_trylock / TryAcquireSRWLockExclusive) */
        arcx_plat_trylock_result tr = arcx_plat_mutex_trylock(mutex);
        if (tr == ARCX_PLAT_TRYLOCK_ACQUIRED) {
            /* Step 3 (MANDATORY post-lock state re-check!):
             * Caller 100% deterministically OWNS mutex because trylock returned ACQUIRED! */
            int32_t s_after = atomic_load_explicit(&coord->coord_state, memory_order_acquire);
            if (s_after == ARCX_COORD_POISONED) {
                arcx_plat_mutex_unlock(mutex); /* SAFE: guaranteed 1:1 lock ownership */
                return ARCX_COORD_LOCK_POISONED;
            }
            return ARCX_COORD_LOCK_HELD; /* Lock 100% HELD and Coordinator confirmed NOT POISONED */
        }

        if (tr == ARCX_PLAT_TRYLOCK_ERROR) {
            /* Native trylock itself failed (not EBUSY): capture OS err & latch POISONED */
            coord_capture_err_and_latch_poison(coord);
            return ARCX_COORD_LOCK_POISONED;
        }

        /* Step 4 (tr == ARCX_PLAT_TRYLOCK_BUSY): Lock currently held by another thread.
         * Either a healthy thread is in a microsecond CS (will release momentarily),
         * OR a faulted thread exited wait with INDETERMINATE and is latching/latched POISONED.
         * Re-check state immediately, then bounded yield / 1 ms backoff! */
        if (atomic_load_explicit(&coord->coord_state, memory_order_acquire) == ARCX_COORD_POISONED) {
            return ARCX_COORD_LOCK_POISONED;
        }
        if (spin_iter < 4u) {
            spin_iter++;
            arcx_plat_thread_yield(); /* sched_yield() / SwitchToThread() */
        } else {
            arcx_plat_backoff_sleep_ms(1u); /* Finite <= 1 ms sleep; NEVER unconditional OS lock wait */
        }
    }
}
```

### 4.3 线性化证明与并发交错完全性（Linearization Proof）

**不变量与前提（全部由 §4.2–§4.4 结构性保证）：**
- **(P1) 唯一永久持锁源：** Coordinator 的两把叶锁（`cache_mutex` / `zip_gate_mutex`）保护区仅含内存态微秒级查表、预算加减与槽位登记，**严禁持锁执行 L4、文件 I/O、休眠或交叉请求另一把锁**；任何健康持锁线程必定在有限微秒内调用 `unlock()` 释放锁。
- **(P2) 错误路径即刻无锁毒化：** 唯一允许不调用 `unlock()` 退出持锁路径的情形，是 `cond_timedwait_ms`（或内部故障）返回 **`ARCX_PLAT_WAIT_ERROR_NATIVE (-2)`**；该路径在返回后**不申请任何锁、不分配内存**，直接执行 `atomic_store_explicit(&coord->coord_state, ARCX_COORD_POISONED, memory_order_seq_cst)`（全局线性化点 `T_poison`）。
- **(P3) 非阻塞原子试探：** `pthread_mutex_trylock` 与 `TryAcquireSRWLockExclusive` 在所有合法实现上均为非阻塞操作，遇到 `EBUSY` / `0` 在有限机器指令内立刻返回，**永不阻塞在目标互斥锁的等待队列上**。

**全交错穷举证明（证明任一线程永不永久阻塞在已 `POISONED` 的 Coordinator 上）：**
- **交错 1（TOCTOU A/B — 先见 `ACTIVE`，暂停，后变 `POISONED`，锁仍被故障线程持有）：**
  Thread A 恢复后调 `trylock` -> 因锁被持有，**非阻塞**返 `BUSY (1)` -> 紧接读取 `coord_state`（因 `T_poison` 使用 `seq_cst`，`load_acquire` 必然观测到 `POISONED`）-> 立即退出返回 `ARCX_COORD_LOCK_POISONED`（0 阻塞、0 `unlock` 调用）。
- **交错 2（TOCTOU C — `trylock` 与 `T_poison` 交错，锁恰好未被故障线程持有导致 `trylock` 返回 `ACQUIRED`）：**
  Thread A 的 `trylock` 返回 `ACQUIRED (0)` -> **Thread A 本身通过此次 `trylock` 严格获得确定性独占所有权** -> 立即执行 Step 3 持锁重检 `coord_state == POISONED` -> Thread A **确定性安全调用 `arcx_plat_mutex_unlock(mutex)`** 并退出返 `ARCX_COORD_LOCK_POISONED`（绝非盲目解锁未知锁，且零共享数据修改）。
- **交错 3（时序窗口 — Thread B 刚返回 `WAIT_ERROR_NATIVE (-2)` 尚未执行到 `T_poison`，Thread A 先读 `ACTIVE` 并见 `BUSY`）：**
  Thread A 进入 Step 4 `yield` / `1 ms` 有界退避循环；由于 Thread B 在 (P2) 下**无条件、无阻塞**地在数条指令内到达 `T_poison`（或其余健康持锁线程在微秒级临界区结束后必定释放锁），在有限时间内必发生以下二者之一：**a)** Thread A 在下一次（`<= 1 ms`）循环读到 `coord_state == POISONED` 并退出；或 **b)** 锁释放后 Thread A 拿到 `trylock`，并于 Step 3 见 `POISONED` 后安全解锁退出。
- **交错 4（线性化点 `T_poison` 与正在执行的临界区、缓存提交的先后关系）：**

| 操作与 `T_poison` 的相对顺序 | 临界区状态与动作语义 | 允许完成 / 必须拒绝结论 |
|---|---|---|
| **查询与 `*out_report` 交付均发生在 `T_poison` 之前** | 完整持锁建槽、健康 L4、持锁提交并已解锁交付调用方 | **允许完成**；既已交付的不可变 `report` 快照继续只读有效并可正常 `report_free()` |
| **`trylock` 发生在 `T_poison` 之后（或刚拿锁在 Step 3 见 `POISONED`）** | 尚未开始修改共享表 / 尚未写入缓存 | **必须拒绝**；若 `trylock == ACQUIRED` 则立即安全 `unlock()`；禁止读/写共享状态、禁止启动或提交 L4 |
| **锁外刚完成 L4，准备回写全局缓存时遇到 `T_poison`** | `arcx_coord_mutex_lock_or_poison` 见 `POISONED` 直接失败 | **必须拒绝提交！** 跳过加锁（绝不硬等可能被故障线程持有的 `cache_mutex`），丢弃 L4 结果，销毁私有 `struct archive *`，返 `ARCX_ERR_INTERNAL` (`*out_report = NULL`) |
| **健康线程已在 `T_poison` 前拿到 `cache_mutex` 准备提交全局缓存** | **强提交门禁：** 在修改全局缓存/`in_flight` 前在锁内再查 `atomic_load_acquire(&coord_state)`：<br>a) 若此时已见 `POISONED` -> 放弃缓存写入、`unlock()` 退错；<br>b) 若微秒写完并 `unlock()` 准备交付 `*out_report` 前复查已见 `POISONED` -> 释放私建 `report` 草稿、置 `*out_report = NULL` 返 `ARCX_ERR_INTERNAL` | **临界区内见 `POISONED` 必拒缓存提交；跨 `T_poison` 未交付完的 Query 必拒交付报告（`T_poison` 后没有任何线程再读全局缓存，双保险 zero leak / zero phantom commit）** |

### 4.4 Coordinator 全 Wait 路径全面审计表（禁用无超时 `cond_wait` 证明）

**结论：** 本轮审查确认原有设计对 `Shutdown / Teardown` 及通用内部等待留有 `arcx_plat_cond_wait()` 口子；若被等待的线程遭遇 `POISONED`，因毒化后无法安全保证跨线程 `Signal`/`Broadcast` 必达，无超时 `cond_wait()` 存在永久挂起风险。**现正式确立刚性审计规则：Backend Manager Coordinator 全部执行期与关闭期路径 100% 禁止使用无超时 `arcx_plat_cond_wait()`！**

| Coordinator 位置 / 组件 | 原先机制 | 第四轮审计与调整后机制 | Poisoned 无 Signal/Broadcast 下的有限退出时间证明 | 是否满足要求 |
|---|---|---|---|---|
| **1. `cache_mutex` 获取**（入口、L4 前、L4 后提交、退出清理） | 读状态 + `mutex_lock`（存在 TOCTOU 永久阻塞风险） | **`arcx_coord_mutex_lock_or_poison()`**（`trylock` + 前后两次状态重检 + `<= 1 ms` 退避） | 每次 `trylock` 非阻塞，每次退避 `<= 1 ms`，下一轮立即感知 `coord_state == POISONED` 并安全退出 | **是（已修复）** |
| **2. `zip_gate_mutex` 获取** | `mutex_lock` | **`arcx_coord_mutex_lock_or_poison()`**（`trylock` + 状态重检 + `<= 1 ms` 退避） | 同上，非阻塞 `trylock` + `<= 1 ms` 退避确保有限退出，零永久锁等待 | **是（已修复）** |
| **3. Single-Flight 等待**（`probe_cond` + `cache_mutex`） | `cond_timedwait_ms(..., <= 5 ms)` | 保持 **`cond_timedwait_ms(..., slice <= 5 ms)`** + 醒后首检 `coord_state == POISONED` + `check_checkpoint()` | 即使无人 `broadcast(&probe_cond)`，健康等待者最迟在 `<= 5 ms` 切片（+ OS 调度）到期 `TIMEOUT`（100% 重持锁），读到 `POISONED` 禁再等待，干净 `unlock(cache_mutex)` 并退出 | **是** |
| **4. BudgetPool 等待**（`probe_cond` + `cache_mutex`） | `cond_timedwait_ms(..., <= 5 ms)` | 保持 **`cond_timedwait_ms(..., slice <= 5 ms)`** + 醒后首检 `coord_state == POISONED` + `check_checkpoint()` | 同上：`TIMEOUT` 重持锁后第一时间见 `POISONED` 立即中止等待并合法解锁，绝不依赖 `signal` | **是** |
| **5. ZIP Gate 等待**（`zip_gate_cond` + `zip_gate_mutex`） | `cond_timedwait_ms(..., <= 5 ms)` | 保持 **`cond_timedwait_ms(..., slice <= 5 ms)`** + 醒后首检 `coord_state == POISONED` + `check_checkpoint()`；退出后重取 `cache_mutex` 时改用 `lock_or_poison` | 最迟 `<= 5 ms` 切片（+ OS 调度）到期重持 `zip_gate_mutex` 见 `POISONED` 干净 `unlock(zip_gate_mutex)`；随后**跳过 `cache_mutex` 直接失败退出**（不死等可能毒化的 `cache_mutex`） | **是（已加强）** |
| **6. Shutdown / Teardown**（`ACTIVE -> DRAINING` 排空期） | 若使用无超时 `cond_wait()` 等待 `in_flight == 0` 会在他线程 `POISONED` 后永久卡死 | **强制改用：`arcx_coord_mutex_lock_or_poison()` + 有限切片 `cond_timedwait_ms(&drain_cond_or_probe_cond, &cache_mutex, 5u)` 循环** | 每轮加锁与 `<= 5 ms` 切片均首检 `coord_state == POISONED`；一旦发现其他线程在排空期触发 `POISONED`，Shutdown 立即终止等待并跃迁至 `POISONED` Quarantine 退出（跳过 `pthread_*_destroy` / `initialized` 清理），零无限挂起 | **是（已调整）** |
| **7. `arcx_plat_cond_wait()` 原语本身** | 未禁止 Coordinator 调用 | **保留为底层平台完整原语，但加注文档硬红线：Coordinator 全路径严禁调用！** | 所有 Coordinator 等待路径 100% 收口至 `cond_timedwait_ms(..., <= 5 ms)` + `lock_or_poison` | **是** |

---

## 5. 五路径 `cond_wait` / `cond_timedwait_ms` 所有权与 `POISONED` 状态机对照摘要

*(完整五路径对照见前序收敛规则并同步应用 Poison-aware 锁原语：)*
1. **调用前参数校验失败 / POSIX 时钟读或溢出失败** -> **`ARCX_PLAT_WAIT_ERROR_PRECHECK (-1)`**（未进入 OS wait，锁 **HELD**，不毒化协调器，正常清理并 `unlock`）。
2. **正常唤醒 (`SIGNALED = 0`) / 超时 (`TIMEOUT = 1`)** -> 锁 **100% RE-ACQUIRED**；醒后第一条检查 `atomic_load_acquire(&coord_state) == POISONED`，若已毒化则**禁再次 `wait`、禁写缓存、仅按确定持锁路径 `unlock` 本锁并中止**（且不得跨越请求另一把锁）。
3. **原生 OS wait 返回非超时系统错** -> **`ARCX_PLAT_WAIT_ERROR_NATIVE (-2)`** -> 锁 **`INDETERMINATE`** -> **严禁 `unlock()` 或改写共享表** -> 采集真实 OS 错误并原子置 `coord_state = ARCX_COORD_POISONED` -> 进入不可恢复终端 Quarantine（禁用常规 `destroy`）。
4. **有限切片 Cancel 与 Opaque `arcx_context_get_limits()` & `clear_seq -> seq_cst`：** 保持 `ARCX_SYNC_CANCEL_SLICE_MS = 5u`（非 Windows 实时 SLA，记录 `min/p50/p95/max` 分布）、栈 `arcx_resource_limits` + `arcx_context_get_limits()`、`CTX-C1`、`platform_posix.c:63` `clear_seq` 对齐 `memory_order_seq_cst` 等已收敛约束不变。
