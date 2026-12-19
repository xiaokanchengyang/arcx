# ARCX `P1-03-02` 跨平台同步原语与协调器并发协议设计规范（第五轮审查修订版）

- **状态：** `PROPOSED_FOR_PREREQUISITE_REVIEW`（**仅设计文档修订，本轮不实现任何 `.c` / `.h` 源码，维持 30/30 导出符号与 `ARCX_API_FROZEN == 0`**）
- **目标分支：** `phase1-p1-03-02-prerequisites`（第五轮修订基于 `5f0d230186fb122721be05a57fcc3fdac0fae33e`）
- **归属层：** 内部平台适配层 [`src/libarcx/platform/platform.h`](src/libarcx/platform/platform.h)、`platform_posix.c`、`platform_win32.c` 与未来内部 Coordinator（**严禁暴露至 `include/arcx/` 公共头与导出表**）
- **第五轮核心重构摘要：**
  1. **P0-01 + P1-03（Poison-Aware Commit Admission 协议）：** 引入单一 32-bit 原子控制字 `coord_ctrl`（`Packed State [UNINIT/ACTIVE/DRAINING/POISONING/POISONED] + Active Commit Count`），全读写统一 `memory_order_seq_cst` / Win32 `InterlockedCompareExchange`，实现与无阻塞 `arcx_coord_mutex_lock_or_poison()` 正交的双层提交准入屏障与报告发布门禁；
  2. **P0-02（废弃 Coordinator 路径的 Condition Variable 等待）：** 针对 `pthread_cond_timedwait` / `SleepConditionVariableSRW` 超时后须重取关联 Mutex 导致可能永久卡死 OS 内部的致命缺陷，**Coordinator 全路径（Single-Flight、BudgetPool、ZIP Gate、Shutdown）彻底废弃 `probe_cond` / `zip_gate_cond` / `cond_timedwait`**，改用**不依赖原 Coordinator Mutex 的原子通知代际 `notify_seq` + 单调有限切片休眠（Option B）+ Poison-Aware `trylock`**；
  3. **P1-04（POSIX `attr_destroy` 措辞精确对齐 IEEE Std 1003.1-2017）：** 严格区分标准明文约定与 ARCX 主动防御隔离策略。

---

## 1. 设计目标、原生存储策略与选型依据

### 1.1 直接原生存储与私有头隔离
1. 在**严格私有**的 [`src/libarcx/platform/platform.h`](src/libarcx/platform/platform.h) 中，`#if defined(_WIN32)` 引入 `#ifndef WIN32_LEAN_AND_MEAN` + `<windows.h>`，`#else` 引入 `<pthread.h>` 与 `<stdatomic.h>`；
2. 直接存储原生 **`SRWLOCK native;` / `CONDITION_VARIABLE native;`**（Win32）与 **`pthread_mutex_t native;` / `pthread_cond_t native;`**（POSIX），消除 C11 `6.5p7` 严格别名与对齐风险（`_Static_assert` 核验）；
3. **公共头隔离门禁：** `include/arcx/*.h` 永不 `#include "platform/platform.h"`、`<windows.h>`、`<pthread.h>` 或 `<stdatomic.h>`（`-std=c11`/`-std=c++17` 消费者校验，`T-SYNC-12`）。

### 1.2 平台原语分工：**Coordinator 正式废弃 CondVar 等待**
- **Mutex 层（Coordinator & 通用）：** POSIX `PTHREAD_MUTEX_NORMAL` + `pthread_mutex_trylock` / Win32 排他 `SRWLOCK` + `TryAcquireSRWLockExclusive`。**Coordinator 严禁直接调用阻塞式 `arcx_plat_mutex_lock()`**。
- **Coordinator 等待层（Option B — 彻底替换 `probe_cond` / `zip_gate_cond`）：** 采用**无锁原子代际计数 `arcx_plat_atomic_u32 notify_seq` + 单调有限切片休眠 `arcx_plat_wait_slice_ms(slice_ms)`**（POSIX `clock_nanosleep(CLOCK_MONOTONIC, ...)` / Win32 `Sleep(slice_ms)`）+ `arcx_coord_mutex_lock_or_poison()`。**Coordinator 全路径 100% 不再持有或创建 `probe_cond` / `zip_gate_cond`!**
- **通用底层 `arcx_plat_cond_*` 保留定位：** 仅作为内部平台层低阶测试/非 Poisoned 完整性原语（用于 `T-SYNC-04`–`09` 与 **`T-SYNC-13G` 超时重取竞争实证**），**Coordinator 源码禁止调用 `arcx_plat_cond_wait()` 或 `arcx_plat_cond_timedwait_ms()`**。

---

## 2. 内部同步抽象接口草案与错误传递契约

```c
/* Strictly internal: src/libarcx/platform/platform.h (NEVER expose in include/arcx/) */
#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
typedef struct arcx_plat_atomic_u32 { volatile LONG raw; } arcx_plat_atomic_u32;
#else
#  include <pthread.h>
#  include <stdatomic.h>
typedef struct arcx_plat_atomic_u32 { _Atomic uint32_t raw; } arcx_plat_atomic_u32;
#endif

typedef struct arcx_plat_mutex {
#if defined(_WIN32)
    SRWLOCK native;
#else
    pthread_mutex_t native;
#endif
    uint8_t initialized; /* Caller must zero-init ({0}) before first init */
} arcx_plat_mutex;

/* Note: arcx_plat_cond is retained ONLY as a low-level platform primitive
 * (for T-SYNC-04..09 / T-SYNC-13G); BANNED in all Coordinator execution/shutdown paths! */
typedef struct arcx_plat_cond {
#if defined(_WIN32)
    CONDITION_VARIABLE native;
#else
    pthread_cond_t native;
#endif
    uint8_t initialized;
} arcx_plat_cond;

#define ARCX_PLAT_INIT_OK                         0
#define ARCX_PLAT_INIT_ERR_CLEAN                 (-1)
#define ARCX_PLAT_INIT_ERR_LIVE_ROLLBACK_FAILED  (-2)

typedef enum arcx_plat_trylock_result {
    ARCX_PLAT_TRYLOCK_ACQUIRED =  0, /* Exclusively acquired; caller 100% owns unlock */
    ARCX_PLAT_TRYLOCK_BUSY     =  1, /* Held by another owner; caller does NOT hold mutex */
    ARCX_PLAT_TRYLOCK_ERROR    = -1  /* Precheck invalid or native trylock system error; NOT held */
} arcx_plat_trylock_result;

typedef enum arcx_plat_wait_result {
    ARCX_PLAT_WAIT_SIGNALED       =  0,
    ARCX_PLAT_WAIT_TIMEOUT        =  1,
    ARCX_PLAT_WAIT_ERROR_PRECHECK = -1, /* Pre-wait arg/range/clock failure; mutex STILL HELD */
    ARCX_PLAT_WAIT_ERROR_NATIVE   = -2  /* Native OS wait system error; mutex ownership INDETERMINATE */
} arcx_plat_wait_result;

/* Sequential-consistency atomic helpers (identical C11 seq_cst & Win32 Interlocked semantics) */
uint32_t arcx_plat_atomic_u32_load_seq(const arcx_plat_atomic_u32 *a);
int      arcx_plat_atomic_u32_cas_seq(arcx_plat_atomic_u32 *a, uint32_t *expected, uint32_t desired);
uint32_t arcx_plat_atomic_u32_inc_seq(arcx_plat_atomic_u32 *a);

/* Mutex & Mutex-independent Wait Slice primitives */
int arcx_plat_mutex_init(arcx_plat_mutex *m);
int arcx_plat_mutex_destroy(arcx_plat_mutex *m);
int arcx_plat_mutex_is_initialized(const arcx_plat_mutex *m);
int arcx_plat_mutex_lock(arcx_plat_mutex *m); /* BANNED in Coordinator! Use lock_or_poison */
arcx_plat_trylock_result arcx_plat_mutex_trylock(arcx_plat_mutex *m);
int arcx_plat_mutex_unlock(arcx_plat_mutex *m);
void arcx_plat_thread_yield(void);
int  arcx_plat_wait_slice_ms(uint32_t slice_ms); /* Monotonic sleep [1..60000 ms]; 0=yield; -1 on OS sleep error */

/* Low-level CondVar primitives (BANNED in Coordinator!) */
int arcx_plat_cond_init(arcx_plat_cond *c);
int arcx_plat_cond_destroy(arcx_plat_cond *c);
int arcx_plat_cond_is_initialized(const arcx_plat_cond *c);
arcx_plat_wait_result arcx_plat_cond_wait(arcx_plat_cond *c, arcx_plat_mutex *m);
arcx_plat_wait_result arcx_plat_cond_timedwait_ms(arcx_plat_cond *c, arcx_plat_mutex *m, uint32_t timeout_ms);
int arcx_plat_cond_signal(arcx_plat_cond *c);
int arcx_plat_cond_broadcast(arcx_plat_cond *c);
```

### 2.1 POSIX `pthread_*` 与系统休眠错误传递规则
1. **12+2 `pthread_*` API 不设置 `errno`：** 全部直接返回 `int` 错误号，封装层必须在局部清理后显式写回 `errno = saved_rc`（超时返回 `ETIMEDOUT` 置 `errno = 0`）。前置参数校验错 POSIX 置 `errno = EINVAL`、Win32 置 `SetLastError(ERROR_INVALID_PARAMETER)`。
2. **`arcx_plat_wait_slice_ms(slice_ms)` 错误语义（Fail-Closed）：**
   - `slice_ms == 0u || slice_ms > 60000u` -> 参数错（`0u` 可约定立即返回或仅允许 `[1..60000]`；固定：`slice_ms == 0` 调 `yield` 返 `0`，`slice_ms > 60000u` 置 `EINVAL`/`ERROR_INVALID_PARAMETER` 返 `-1`）；
   - **POSIX：** 使用 `clock_nanosleep(CLOCK_MONOTONIC, 0, &req, &rem)`；若返回 **`EINTR`**：计算单调剩余时间继续睡满本切片（或返回 `0` 交由外层立即提前察觉 `POISONED`/cancel——后者更优：允许 `EINTR` 早醒返 `0` 令外层立刻复查原子控制字，零死循环）；若返回非 `0` 且非 `EINTR`（如 `EINVAL`/`ENOTSUP`）-> `errno = rc`，**返回 `-1`（外层立即 Fail-Closed 触发 `POISONED` 或 `ARCX_ERR_INTERNAL`）**！
   - **Win32：** `Sleep(slice_ms)`（`void` 无失败返回，前提已在入口拦截 `slice_ms > 60000u` 与 `INFINITE`）。

---

## 3. POSIX / Windows 生命周期与 `attr_destroy` 精确规范

### 3.1 POSIX 初始化回滚与 `pthread_*attr_destroy` 双重失败（P1-04 精确对齐 IEEE Std 1003.1-2017）

1. **保留第三轮 `*_init == 0` 成功后 `attr_destroy != 0` 原生回滚机制：**
   - `pthread_mutex_init` / `pthread_cond_init` 返回 `0` 时立即置 `obj->initialized = 1`；若随后 `pthread_*attr_destroy(&attr)` 返回 `rc_ad != 0`（记 `saved_attr_err = rc_ad`），立刻调用 `rc_del = pthread_*_destroy(&obj->native)`：
     - `rc_del == 0` -> 确认原生对象已回收，清 `obj->initialized = 0`，`errno = saved_attr_err`，返 `-1`（无需调用方再销毁）；
     - `rc_del != 0` -> **严禁清零！保持 `obj->initialized = 1`**，`errno = rc_del`，返 `-2`（配合 `_is_initialized() == 1` 明确对象仍存活，调用方必须处理或隔离）。
2. **主失败后 `pthread_*attr_destroy` 双重失败的“标准 vs 策略”明确分层（P1-04 校准）：**
   - **IEEE Std 1003.1-2017（POSIX.1-2017）明文规定：**
     1. `pthread_mutexattr_destroy()` / `pthread_condattr_destroy()` 成功返回 `0`，失败直接返回非零错误号（不设置 `errno`）；
     2. 已成功销毁的属性对象若未重新 `*_init` 而再被使用，行为未定义（UB）；
     3. **标准未明确保证的事项：** POSIX.1-2017 **没有**规定当 `pthread_*attr_destroy()` 自身返回非零错误时属性对象的内部状态必定完整释放，也**没有**规定对其再次调用 `destroy` 是否安全可恢复。
   - **ARCX 自行选择的防御隔离策略（明确区分，不冒充标准保证）：**
     1. **严禁使用 `(void)pthread_*attr_destroy(&attr)` 静默丢弃错误并宣称“属性资源必定 100% 清理”；**
     2. 一旦在配置或 `*_init` 失败（`saved_primary_rc`）后的清理中观察到 `rc_ad = pthread_*attr_destroy(&attr) != 0`：ARCX 主动将该作用域局部 `attr` 标记为 **本地不可再复用并孤立废弃（`ATTR_CLEANUP_UNCONFIRMED`）**，**绝不第二次调用 `pthread_*attr_destroy(&attr)`**（防重复销毁触发未定义行为）；
     3. 因主路径 `obj->native` 从未建立，`obj->initialized` 准确维持 `0`（不诱导上层对未初始化 `obj->native` 调 `pthread_*_destroy`），保留主错误 `errno = saved_primary_rc` 返 `-1`；
     4. **保留次级错误并诚实披露资源风险：** 通过内部次级诊断记录槽/计数器保存 `secondary_attr_destroy_rc = rc_ad`，如实报告“此局部属性对象若在特定 libc 实现下持有内部附加资源，其释放未被确认”。

```mermaid
stateDiagram-v2
    [*] --> UNINIT: "obj = {0}, initialized = 0"
    UNINIT --> ATTR_CREATED: "pthread_*attr_init() == 0"
    UNINIT --> INIT_FAIL_CLEAN: "NULL / attr_init != 0 -> return -1 (init=0)"

    ATTR_CREATED --> ATTR_CONFIGURED: "settype(NORMAL) / setclock(MONOTONIC) == 0"
    ATTR_CREATED --> CLEANUP_ATTR_ON_ERR: "settype / setclock != 0 (saved_primary_rc)"

    ATTR_CONFIGURED --> NATIVE_LIVE: "pthread_*_init == 0 [SET init=1]"
    ATTR_CONFIGURED --> CLEANUP_ATTR_ON_ERR: "pthread_*_init != 0 (saved_primary_rc)"

    CLEANUP_ATTR_ON_ERR --> INIT_FAIL_CLEAN: "attr_destroy == 0 -> return -1 (init=0)"
    CLEANUP_ATTR_ON_ERR --> ATTR_CLEANUP_UNCONFIRMED: "attr_destroy != 0 (rc_ad) -> log secondary err, NO retry destroy, keep init=0, return -1"

    NATIVE_LIVE --> READY: "attr_destroy == 0 -> return 0 (init=1)"
    NATIVE_LIVE --> ROLLBACK_NATIVE: "attr_destroy != 0 (saved_attr_err)"

    ROLLBACK_NATIVE --> INIT_FAIL_CLEAN: "pthread_*_destroy == 0 [SET init=0, errno=saved_attr_err] -> return -1"
    ROLLBACK_NATIVE --> LIVE_ROLLBACK_FAILED: "pthread_*_destroy != 0 [KEEP init=1, errno=rc_del] -> return -2"
```

### 3.2 Windows 原生对象（`SRWLOCK` / `CONDITION_VARIABLE`）生命周期策略
1. 无 Win32 `DestroySRWLock` / `DestroyConditionVariable` syscall，亦无 `EBUSY` 探测；
2. **严禁**依赖内部内存布局，**严禁**在通用 `destroy` 中将 `memset(&obj->native, 0, sizeof(obj->native))` 作为销毁必要步骤；
3. 仅在确认所有持有者与等待者完全退出（`POISONED` / `QUARANTINED` 禁销毁）后，清包装生命周期标记 `initialized = 0`；
4. 重新初始化时**必须**显式调用 **`InitializeSRWLock(&m->native)`** / **`InitializeConditionVariable(&c->native)`**。

---

## 4. P0-01 + P1-03：Poison-Aware 提交准入线性化协议与 `coord_ctrl` 内存模型

### 4.1 为什么“加一次 `atomic_load` 检查”仍然失败？
第四轮方案中，Poisoned 触发方不持有 `cache_mutex`，直接写 `coord_state = POISONED`；而 Thread A 持有 `cache_mutex` 后先检 `coord_state == ACTIVE`，随后暂停在写缓存前，恢复后继续写入共享缓存——因为单靠一次前置 load 与后续非原子写内存之间没有互斥或原子准入计数，Thread A 无法阻止在写缓存期间 `coord_state` 已变更为终态 `POISONED`。

### 4.2 选定协议：`Packed Atomic State + Active Commit Count`（32-bit `coord_ctrl`）

Coordinator 持有一个独立于所有互斥锁的 **32-bit 唯一原子控制字 `arcx_plat_atomic_u32 coord_ctrl`**：

```text
 31   29 28                                                      0
+-------+---------------------------------------------------------+
| state |                  active_commits (29-bit)                |
+-------+---------------------------------------------------------+
state 编码 (state_val << 29):
  0 = ARCX_COORD_UNINIT       (未初始化 / Clean Destroyed 后可复用)
  1 = ARCX_COORD_ACTIVE       (健康运行态，允许新提交准入)
  2 = ARCX_COORD_DRAINING     (关闭排空态，拒绝新提交准入，等待 active_commits 归 0)
  3 = ARCX_COORD_POISONING    (已触发毒化！拒绝一切新读/新锁/新提交/新报告交付；等待既已准入之微秒级写完成归零)
  4 = ARCX_COORD_POISONED     (终态不可恢复隔离态：active_commits 必定 == 0，永不产生新写)
  5 = ARCX_COORD_QUARANTINED  (Shutdown BUSY 超时隔离态，禁止对其调 pthread_*_destroy)
```

```mermaid
stateDiagram-v2
    [*] --> UNINIT: "state=0, commits=0"
    UNINIT --> ACTIVE: "Init OK -> (ACTIVE, 0)"
    ACTIVE --> ACTIVE: "begin_commit CAS: (ACTIVE, c)->(ACTIVE, c+1); end_commit CAS: ->(ACTIVE, c-1)"
    ACTIVE --> DRAINING: "Shutdown: CAS (ACTIVE, c)->(DRAINING, c)"
    ACTIVE --> POISONED: "Poison trigger when commits==0: CAS (ACTIVE, 0)->(POISONED, 0)"
    ACTIVE --> POISONING: "Poison trigger when commits>0: CAS (ACTIVE, c)->(POISONING, c)"
    DRAINING --> DESTROYED: "commits==0 & in_flight==0 -> destroy==0"
    DRAINING --> POISONED: "Poison trigger when commits==0: CAS (DRAINING, 0)->(POISONED, 0)"
    DRAINING --> POISONING: "Poison trigger when commits>0: CAS (DRAINING, c)->(POISONING, c)"
    DRAINING --> QUARANTINED: "Shutdown BUSY/Timeout (no wait forever)"
    POISONING --> POISONED: "Last end_commit CAS: (POISONING, 1)->(POISONED, 0)"
    POISONED --> POISONED: "Terminal invariant: commits==0 forever, ZERO writes"
    QUARANTINED --> QUARANTINED: "Terminal invariant: NO destroy"
```

### 4.3 C11 内存模型与 POSIX / Win32 原子操作清单（P1-03 规范）

**彻底消除 `store_seq_cst` 与 `load_acquire` 混用问题：** 依照 ISO/IEC 9899:2011 §7.17.3，当仅用 `store_seq_cst` 配对 `load_acquire` 时，`load_acquire` 并不进入全局顺序一致性全序 `S`。**本协议强制规定：`coord_ctrl` 的全部读（`load`）与读-改-写（`CAS`）在 POSIX 与 Win32 下均采用严格顺序一致性语义（`memory_order_seq_cst`）：**

| 操作 | 内部操作原语 | POSIX C11 内存序 | Win32 实现与语义 | 与 `coord_ctrl` 修改序关系 |
|---|---|---|---|---|
| **1. 状态读取 / 发布门禁复核** | `arcx_plat_atomic_u32_load_seq(&coord_ctrl)` | `atomic_load_explicit(&raw, memory_order_seq_cst)` | `InterlockedCompareExchange(&raw, 0, 0)`（全屏障 RMW 读取，Win32 x86_64/ARM64 全 `seq_cst`） | **直接落入单一全局全序 `S` 与 `coord_ctrl` 单原子修改序** |
| **2. 提交准入 `begin_commit`** | `arcx_coord_begin_commit()` | `CAS` 循环：`expected = (ACTIVE \| c)`, `desired = (ACTIVE \| (c+1))`, `seq_cst / seq_cst` | `InterlockedCompareExchange(&raw, desired, expected)` | 仅当 `state == ACTIVE` 时方递增 `active_commits`；与毒化 CAS 构成严格全序互斥 |
| **3. 提交结束 `end_commit`** | `arcx_coord_end_commit()` | `CAS` 循环：`(s, c) -> ((s == POISONING && c == 1) ? POISONED : s, c - 1)`, `seq_cst / seq_cst` | `InterlockedCompareExchange` 循环 | 最后退出提交的线程若见 `POISONING && c==1` 原子晋升 `(POISONED, 0)` |
| **4. 毒化触发 `latch_poison`** | `arcx_coord_latch_poison()` | `CAS` 循环：若 `s in {ACTIVE, DRAINING}` -> 设 `(c == 0 ? POISONED : POISONING, c)`, `seq_cst / seq_cst` | `InterlockedCompareExchange` 循环 | 唯一全局触发线性化点 `T_poison_req`；无锁、非阻塞，不碰 `cache_mutex` |
| **5. 报告发布终审门禁** | `arcx_coord_publish_gate()` | **持单次独立检查或 0-突变 `CAS`：** `(ACTIVE \| c) -> (ACTIVE \| c)`, `seq_cst / seq_cst` | `InterlockedCompareExchange` 读检 | 成功交付 `*out_report` 前必证在 `S` 中仍处于 `ACTIVE` |
| **6. 无锁唤醒代际** | `arcx_plat_atomic_u32_inc_seq(&notify_seq)` | `atomic_fetch_add_explicit(..., 1u, memory_order_seq_cst)` + `load_seq` | `InterlockedIncrement` / `InterlockedCompareExchange(..., 0, 0)` | 在协调互斥锁外唤醒时保证与状态写入间的发布可见性 |

**POSIX 与 Win32 语义一致性：** POSIX `_Atomic uint32_t`（`memory_order_seq_cst`）与 Win32 32-bit `volatile LONG` + `InterlockedCompareExchange` 均提供完全一致的跨平台线性化全序 `S`（无 64-bit 撕裂问题、无仅 `acquire` 脱离 `S` 问题）。

### 4.4 唯一线性化点与五大并发交错逐步推演（P0-01 强制推演）

**核心线性化定理（Zero Writes After Terminal `POISONED`）：**
- **准入定理：** 共享缓存与 `in_flight` 完成态的写操作**严格且仅能**发生在一对配对的 `begin_commit() == OK` 与 `end_commit()` 之间；`begin_commit()` 仅在 `coord_ctrl` 的状态位等于 `ACTIVE` 时成功递增 `active_commits`。
- **终态 `POISONED` 不变量：** 一旦在 `coord_ctrl` 全局全序 `S` 中跨过 `T_poison_req`（`state` 离开 `ACTIVE` 进入 `POISONING` 或 `POISONED`），任何后续 `begin_commit()` CAS 100% 失败；只有在所有此前已在全序 `S` 中取得提交许可的线程（`active_commits > 0`）**全部完成内存写入并执行完 `end_commit()` 将 `active_commits` 递减归 `0`** 的那一瞬（线性化点 `T_poisoned_terminal`），`coord_ctrl` 才首次到达 **`(POISONED, 0)`**！因此 **`T_poisoned_terminal` 之后绝对没有任何正在执行或将要开始的缓存写入！**
- **报告发布同一边界：** Query 必须同时在 **`end_commit()` 返回 `ACTIVE`** 且写入 `*out_report` 前最后一刻 **`publish_gate()` 在全序 `S` 中仍观测为 `ACTIVE`** 时，方可交付 `*out_report`；只要在这两步之前或之间进入 `POISONING` / `POISONED`，本次 Query 必须销毁本地私有报告草稿、置 `*out_report = NULL` 并返回 `ARCX_STATUS_ERROR (ARCX_ERR_INTERNAL)`！

**五大交错逐步推演：**

1. **交错 1 — Thread A 已进入 `cache_mutex` 临界区（尚未调 `begin_commit`），Thread B 触发 Poisoned：**
   - **Step 1:** Thread A 经 `lock_or_poison` 拿到 `cache_mutex`，还未执行 `begin_commit()`。
   - **Step 2:** Thread B 在另一路径遇到底层致命错（如休眠 OS syscall 错 / `TRYLOCK_ERROR` / 测试注入 `NATIVE`），调 `latch_poison()` CAS 将 `coord_ctrl` 由 `(ACTIVE, 0)` 改为 `(POISONED, 0)`（全序 `T_poison_req`）。
   - **Step 3:** Thread A 执行 `begin_commit()` CAS 期望 `(ACTIVE, *)` -> 读到 `POISONED` **CAS 失败** -> Thread A 绝不写缓存、绝不改 `in_flight`；因 Thread A 经 `trylock` 确定持有 `cache_mutex`，安全 `unlock(cache_mutex)`、释放私有句柄与 `report` 草稿，返 `ARCX_STATUS_ERROR`（`*out_report == NULL`）。
2. **交错 2 — Thread A 已取得提交许可（`active_commits == 1`）但尚未写缓存，Thread B 触发 Poisoned：**
   - **Step 1:** Thread A 持有 `cache_mutex` 且通过 `begin_commit()` CAS 将 `coord_ctrl` 变为 `(ACTIVE, 1)`，暂停于实际写入缓存行前。
   - **Step 2:** Thread B 调 `latch_poison()` CAS 见 `active_commits == 1 > 0` -> 将 `coord_ctrl` 从 `(ACTIVE, 1)` 变为 **`(POISONING, 1)`**（注意：此刻**尚未**是终态 `POISONED`，新请求、新读、新等待及新 `begin_commit()` 已 100% 阻断！Thread B 立即非阻塞返回失败，绝不卡在 `cache_mutex` 上）。
   - **Step 3:** Thread A 恢复执行 -> 写前/或直接推进至 `end_commit()` 前：由于 `POISONING` 下无任何读/新请求再访问缓存，Thread A 可选择在写前先复检 `load_seq == POISONING` 跳过写入，或直接完成其被准许的微秒级一致写并调用 `end_commit()` -> `end_commit()` CAS 将 `(POISONING, 1)` 精确原子晋升为 **`(POISONED, 0)`** (`T_poisoned_terminal`) 并返回 `state_after == POISONED`!
   - **Step 4:** Thread A 看到 `state_after != ACTIVE`，安全 `unlock(cache_mutex)`，**销毁其私有 `built_report`（绝不发布 `*out_report`！）**，置 `*out_report = NULL` 返 `ARCX_STATUS_ERROR`。
3. **交错 3 — Thread A 正在写缓存（`active_commits == 1`），Thread B 触发 Poisoned：**
   - **Step 1:** Thread A 正在临界区执行纯内存缓存写入（持有 `begin_commit()` 许可 `(ACTIVE, 1)`）。
   - **Step 2:** Thread B 触发 `latch_poison()` -> CAS `(ACTIVE, 1) -> (POISONING, 1)`。写入尚未结束期间，全局状态维持 `POISONING`（**非 `POISONED`**），任何其他线程皆被禁止读缓存与获取提交。
   - **Step 3:** Thread A 完成内存结构体一致写入（无撕裂），调用 `end_commit()` CAS 将 `(POISONING, 1) -> (POISONED, 0)`（**此时全局才正式进入终态 `POISONED`，此后零写入**），见 `state_after == POISONED` 后安全解锁、丢弃私有 `report` 草稿并返 `ARCX_STATUS_ERROR`（`*out_report == NULL`）。
4. **交错 4 — Thread A 已完成缓存提交并退出 `end_commit()`（仍见 `ACTIVE`），尚未对外发布 `*out_report`，Thread B 触发 Poisoned：**
   - **Step 1:** Thread A 结束写操作，`end_commit()` CAS `(ACTIVE, 1) -> (ACTIVE, 0)`，`unlock(cache_mutex)`，本地已构造好 `built_report`。
   - **Step 2:** Thread B 触发 `latch_poison()` CAS `(ACTIVE, 0) -> (POISONED, 0)`。
   - **Step 3:** Thread A 在执行 `*out_report = built_report;` **前紧接执行 `publish_gate()`（`load_seq(&coord_ctrl)`）** -> 在全序 `S` 中读到 `POISONED` -> **拒绝发布！** Thread A 释放 `built_report`，保持 **`*out_report = NULL`** 并返回 `ARCX_STATUS_ERROR`。
5. **交错 5 — Thread B 先触发 Poisoned，Thread A 随后尝试获取提交许可：**
   - **Step 1:** Thread B 原子置 `coord_ctrl = (POISONED, 0)`（`T_poison_req == T_poisoned_terminal`）。
   - **Step 2:** Thread A 在入口 `lock_or_poison` 已大概率被 `load_seq == POISONED` 秒拒；即便此前早已拿锁或正试图 `begin_commit()`，其 `CAS(ACTIVE -> ACTIVE+1)` **必定失败**，零写入并干净解锁退出，`*out_report == NULL`。

### 4.5 `arcx_coord_mutex_lock_or_poison()` 与 `opt_ctx == NULL` 退出/Shutdown 契约（P1-03 #4–#6）

明确区分**单轮退避切片时间**与**整体锁获取总上限**：
- `ARCX_LOCK_BACKOFF_YIELD_ITERS = 4u`：前 4 次争用做 `arcx_plat_thread_yield()`；
- `ARCX_LOCK_BACKOFF_SLICE_MS = 1u`：**单轮休眠长度仅为 `1 ms`**，绝非整个函数总等待上限；
- **总等待上限与四分支行为：**
  1. **`ARCX_PLAT_TRYLOCK_ACQUIRED (0)`：** 调用方 100% 独占持有锁 -> 立即 `load_seq(&coord_ctrl)`：若已处于 `{POISONING, POISONED, QUARANTINED}` 或当前操作不允许的 `DRAINING`，因确定持锁故安全调用 `arcx_plat_mutex_unlock()` 并返相应失败码（`COORD_LOCK_POISONED` / `COORD_LOCK_SHUTDOWN`）；否则返回 `COORD_LOCK_HELD`；
  2. **`ARCX_PLAT_TRYLOCK_ERROR (-1)`：** 底层 `trylock` 失败（非 `EBUSY`）-> 立刻 `arcx_plat_capture_os_error()` 采集错误码并调 `latch_poison()` 原子跃迁至 `POISONING`/`POISONED`，返回 `COORD_LOCK_POISONED`；
  3. **`ARCX_PLAT_TRYLOCK_BUSY (1)`：** 立即复查 `load_seq(&coord_ctrl)`（见 `POISONING`/`POISONED` 立刻退出）-> 执行 `yield` / `arcx_plat_wait_slice_ms(1u)`（若休眠返回 `-1` 则立刻 `latch_poison` 退出）-> 检查总等待上限：
     - 当 **`opt_ctx != NULL`**：同时受 `arcx_context_check_checkpoint()`（取消 / `limits.max_elapsed_ms`）与硬保险上限 `ARCX_COORD_LOCK_MAX_WAIT_MS = 5000u` 约束；超时即返 `ARCX_ERR_RESOURCE_LIMIT` / `ARCX_STATUS_CANCELLED`；
     - 当 **`opt_ctx == NULL`**（例如 **Shutdown / Teardown** 路径）：累计单调经过时间若达 **`ARCX_COORD_LOCK_MAX_WAIT_MS = 5000u`**（约 `10^6` 倍于微秒临界区，判定存在异常卡死），立刻停止等待并返回 **`COORD_LOCK_BUSY_TIMEOUT`**；
  4. **`Shutdown / Teardown`（`opt_ctx == NULL`）完整退出契约：**
     - 进入 `DRAINING` 时以无锁 CAS `(ACTIVE, c) -> (DRAINING, c)`；
     - 等待 `in_flight == 0 && zip_gate_waiters == 0 && active_commits == 0` 期间全部使用 **`arcx_coord_mutex_lock_or_poison(..., NULL)` + 有限切片休眠 `arcx_plat_wait_slice_ms(5u)`**，总排空上限 `ARCX_COORD_SHUTDOWN_WAIT_MAX_MS = 5000u`：
       - 若全部归 `0` 且 `mutex_destroy == 0` -> 状态置 `DESTROYED`，返回 **`ARCX_STATUS_OK`**；
       - 若观测到 `POISONING`/`POISONED` 或 `TRYLOCK_ERROR` -> 停止排空，跳转 **`POISONED` Quarantine（跳过 `pthread_*_destroy` / `initialized` 清理，禁释放仍被潜在引用结构体）**，返回 **`ARCX_STATUS_ERROR (ARCX_ERR_INTERNAL)`**；
       - 若在健康状态下达到 `5000u ms` 排空/加锁 `BUSY` 上限（仍有未退出并发工作或卡死锁）-> 跃迁至 **`ARCX_COORD_QUARANTINED` 隔离态**（**严禁**强行对仍有活跃者/未持有者执行 `pthread_mutex_destroy` 以防 `EBUSY`/UB），返回 **`ARCX_STATUS_ERROR (ARCX_ERR_BUSY)`** 供上层识别。

---

## 5. P0-02：废弃 Coordinator CondVar，全面对比与选用新等待模型

### 5.1 为什么原有 CondVar 切片模型被证伪？
无论是 POSIX `pthread_cond_timedwait(&c, &m, &abs)` 还是 Win32 `SleepConditionVariableSRW(&c, &m, 5, 0)`，OS 契约均规定：**条件超时到期后，内核/库函数在返回调用者之前必须重新获取原关联互斥锁 `m`**（该过程无 `trylock` 版本，亦不受 `5 ms` 超时上限控制）。一旦某个并发线程持锁卡死或因故障未解锁，所有正在 CondVar 超时等待的兄弟线程将在返回瞬间被死死锁在内核 Mutex Re-Acquire 路径内部，永远无法执行到随后的 `POISONED` 检查。

### 5.2 三类候选等待模型 8 维对比评估

| 评估维度 | **方案 A：独立于 Coordinator Mutex 的 OS Event / Self-Pipe Notification**（`eventcount` 模式） | **方案 B（选定方案）：无 Coordinator Mutex 依赖的原子代际计数 + 单调切片休眠 + Poison-Aware `trylock`** | **方案 C：`futex` / `WaitOnAddress` 或 独立私有自足 Notify Mutex+Cond** |
|---|---|---|---|
| **1. POSIX 实现** | 每等待域需一对非阻塞 `pipe()` FDs + `poll(&pfd, 1, slice_ms)` | **纯 POSIX.1-2017：`arcx_plat_atomic_u32 notify_seq` (`_Atomic`) + `clock_nanosleep(CLOCK_MONOTONIC, 0, &req, &rem)` + `trylock`** | `futex` 属 Linux 专有非标准 POSIX（macOS/FreeBSD 不兼容）；独立 Notify Mutex 仍有 `pthread_*_destroy` / OS wait 错误风险 |
| **2. Win32 实现** | 每等待域需 `CreateEventW(manualReset)` HANDLE + `WaitForSingleObject(evt, slice_ms)` | **纯 Vista+ 标准 Win32：`volatile LONG` (`Interlocked*`) + `Sleep(slice_ms)` + `TryAcquireSRWLockExclusive`** | `WaitOnAddress` 需 Win8+ 与额外链接 `Synchronization.lib`（目前未进基础链接白名单） |
| **3. Poisoned 后是否需要获取原失效 Mutex？** | 不在 OS Wait 内获取；仅唤醒后用 `lock_or_poison` 检查 | **绝不！休眠阶段零锁，唤醒后先无锁读 `coord_ctrl == POISONED`，直接不碰失效 Mutex 秒退！** | `futex`/`WaitOnAddress` 不碰；但独立 Notify Mutex 自身仍存在 Re-Acquire 问题 |
| **4. 超时是否真正保证函数按时返回？** | **是**（`poll` / `WaitForSingleObject` 唤醒无附带互斥锁获取） | **100% 是！`clock_nanosleep` / `Sleep` 无任何伴随锁重取，超时即真退出该函数返回调用层** | 私有 Mutex 仍有锁重取；`futex` 可超时返回 |
| **5. 如何避免丢失唤醒？** | 需结合原子 `notify_seq` 实现严谨 `ResetEvent`/pipe-drain 与信号重排协议，容易出 `ResetEvent` 竞态 | **结构性免疫！** `notify_seq` 单调递增；等待前在锁内读 `seen_seq`，任何发布先改内存+`unlock` 再 `atomic_inc(notify_seq)`；每次唤醒必复查 `(coord_ctrl, notify_seq, mutex-trylock pred)` | `futex(FUTEX_WAIT, expected_seq)` 需精准处理 `EAGAIN` |
| **6. 是否可能永久挂起？** | 仅当外部误传 `INFINITE` 或 pipe write 堵塞（未设 `O_NONBLOCK`）时存在风险 | **不可永久挂起：** 单片休眠硬上限 `<= 5 ms` + `trylock` 非阻塞 + `lock_or_poison` 总上限 `5000 ms` + `ctx` deadline | `futex` 无限超时会挂死；私有 CondVar 若遇错同原问题 |
| **7. CPU、延迟与生命周期** | 唤醒亚毫秒；但耗费 FD/HANDLE 配额，存在 `init` `EMFILE`/句柄泄漏、`EBADF` 销毁风险 | **0 内核 FD / 0 HANDLE！** 零初始化失败率与零 OS 等待对象销毁风险；线程挂起让出 CPU（0% 忙等）；唤醒最大切片延迟 `1..5 ms`（Win32 受 ~15.6 ms tick，如实实测 `min/p50/p95/max`） | `WaitOnAddress` 需额外系统 DLL 绑定，跨平台统一成本高 |
| **8. OS 通知/休眠自身失败如何 Fail-Closed** | `pipe()`/`CreateEventW`/`poll`/`WaitForSingleObject` 失败必须关闭并跳 `POISONED` | POSIX `clock_nanosleep` 若返非 `0` 且非 `EINTR`（Win32 `Sleep` 无失败返 `void`）立即保存 `errno`、`latch_poison()`、跳过不安全锁清理并返回 `ARCX_ERR_INTERNAL` | syscall 失败立即 `latch_poison()` fail-closed |

**选用方案 B 的决定性理由：** 方案 B（Mutex-Independent Atomic Notification Generation + Bounded Monotonic Cancel-Slice Sleep + `lock_or_poison`）拥有 **零额外 OS 句柄/FD（零 `EMFILE` 与 teardown 句柄风险）、零内核锁重取、零丢失唤醒与严格 C11/Win32 `seq_cst` 可证明性**；对于 P1-03-02 冷启动/竞争路径（Single-Flight、BudgetPool、ZIP Gate、Shutdown），`1–5 ms` 有界切片延迟与 `T-SYNC-10` 实测分布模型完全契合且消除了所有 CondVar 重取锁隐患。

### 5.3 方案 B 协调器等待流程（替换所有旧 `probe_cond` / `zip_gate_cond`）

Coordinator 内部仅维护一把 `cache_mutex`、一把 `zip_gate_mutex`、一个原子控制字 `coord_ctrl` 及三个无锁原子通知代际计数器 **`sf_budget_seq`**（服务 Single-Flight & BudgetPool）、**`zip_gate_seq`**（服务 ZIP Gate）、**`drain_seq`**（服务 Shutdown）：

1. **Enter Sleep:** 持各自锁判定 `pred` 未满足（且未超时/未取消）-> 记录当前 `seen_seq = load_seq(&chan_seq)` -> **`unlock(mutex)`（明确释放锁！）**。
2. **Wait Slice Loop（零持锁期！）：**
   - 检查 `s = load_seq(&coord_ctrl)`：若为 `POISONING`/`POISONED`（或非 `DRAINING` 路径遇到 `DRAINING`）-> **绝不触碰原 Mutex，直接退出返 `ARCX_ERR_INTERNAL`**；
   - 若 `opt_ctx != NULL` 调 `arcx_context_check_checkpoint()`（取消 -> `ARCX_STATUS_CANCELLED`；超时 -> `ARCX_ERR_RESOURCE_LIMIT`），或检查 `DRAINING` 总限 `5000 ms`；
   - 检查 `load_seq(&chan_seq) != seen_seq` -> 状态已更新，立即跳出进入 Step 3；
   - 否则计算 `slice_ms`（推荐 `1..5 ms`，不超过剩余 deadline）调用 **`arcx_plat_wait_slice_ms(slice_ms)`**：若返回值 `< 0` -> 采集 OS 错、`latch_poison()`、返回 `ARCX_ERR_INTERNAL`；返回 `0` 后进入下一轮先无锁查 `POISONED`/`cancel`/`seq`！
3. **Wakeup Re-entry:** 用 **`arcx_coord_mutex_lock_or_poison(coord, mutex, opt_ctx)`**（内含 `trylock` + 状态重检）重拿锁；若返 `POISONED` 则零碰失效锁秒退，返 `HELD` 后重新检查 `pred`。
4. **Publisher Wakeup:** 完成状态变更（完成 `in_flight`、归还预算、释放 ZIP Gate 或结束 `active_commits`）并 `unlock(mutex)` 后，调用 **`arcx_plat_atomic_u32_inc_seq(&chan_seq)`**（即使无需通知原语也绝不卡死，最多多等 1 个 `<= 5 ms` 切片自动退出）。

---

## 6. Coordinator 锁、原子对象与关系总表（废弃 `probe_cond` / `zip_gate_cond`）

| 同步原语 / 原子对象 | 保护数据结构 / 职责 | 获取与等待方式 | 严禁操作 | 嵌套规则 |
|---|---|---|---|---|
| **`cache_mutex`** | `arcx_runtime_fingerprint`、`probe_epoch`、固有能力缓存表、`in_flight` `(cache_key, epoch)` 槽位、`active_probe_budget_bytes` | **仅限 `arcx_coord_mutex_lock_or_poison()`（`trylock` + `<= 1 ms` 退避 + `5000 ms` 总限）** | **严禁阻塞 `mutex_lock`、严禁持锁 L4、严禁持锁睡眠、严禁请求 `zip_gate_mutex`** | **无**（叶锁） |
| **`zip_gate_mutex`** | `zip_gate_busy`、`zip_gate_waiters` | **仅限 `arcx_coord_mutex_lock_or_poison()`** | **严禁阻塞 `mutex_lock`、严禁持锁 ZIP L4、严禁请求 `cache_mutex`** | **无**（与 `cache_mutex` 零嵌套） |
| **`coord_ctrl`（原子 u32）** | `[state \| active_commits]` 全局协调状态与提交准入计数 | 全操作统一 `memory_order_seq_cst` / Win32 `InterlockedCompareExchange` | 无锁（绝不持锁才读，绝不阻断毒化 CAS） | 全路径安全 |
| **`sf_budget_seq` / `zip_gate_seq` / `drain_seq`** | Single-Flight/Budget、ZIP Gate、Shutdown 无锁唤醒代际 | `inc_seq` / `load_seq` + 锁外 `arcx_plat_wait_slice_ms(<= 5 ms)` | 严禁假设边沿唤醒必达（必配锁外切片重查） | 全路径安全（无锁） |
| **`arcx_context.cancel_flag`** | 跨线程原子取消位 | `set_release` / `load_acquire` / `clear_seq(seq_cst)` | 无任何 OS 锁 | 全路径安全（无锁） |
