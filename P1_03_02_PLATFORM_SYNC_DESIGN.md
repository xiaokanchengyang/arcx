# ARCX `P1-03-02` 跨平台同步原语与协调器并发协议设计规范（第六轮终审收口版）

- **状态：** `PROPOSED_FOR_PREREQUISITE_REVIEW`（**仅设计文档修订，本轮不修改任何 `.c` / `.h` 源码，维持 `30/30` 导出符号、`ARCX_API_FROZEN == 0`、`API APPROVAL = PENDING_APPROVAL`、`PLATFORM SYNC C = NOT STARTED`、`BACKEND MANAGER C = NOT STARTED`**）
- **目标分支：** `phase1-p1-03-02-prerequisites`（第六轮基于 `81636eba46fd7ad49dbcc9aa15f320ef4d99351e`，汇总 4 个并行独立审查 Subagents `Agent A/B/C/D` 发现统一收口）
- **归属层：** 内部平台适配层 [`src/libarcx/platform/platform.h`](src/libarcx/platform/platform.h)、`platform_posix.c`、`platform_win32.c` 与未来内部 Coordinator（**严禁暴露至 `include/arcx/` 公共头与导出表**）
- **第六轮正式定案要点：**
  1. **P0-01 正式决定 — 采纳方案 B（`publish_gate()` `load_seq(&coord_ctrl) == ACTIVE` 为报告发布唯一逻辑线性化点）：** 将**共享 Coordinator 状态零写入不变量**（物理保护于 `begin_commit`..`end_commit` 之间）与**调用方私有不可变报告交付**（线性化于 `T_publish = publish_gate()`，与 `coord_ctrl` 终态无共享内存写入）正式分离；
  2. **P0 共享字段全量审计 + `ACTIVE | DRAINING` 清理许可：** 全部 14 个共享/局部字段建立明确写入保护矩阵；`in_flight` 移除、预算释放、`zip_gate` 释放/等待计数递减采用 `ACTIVE | DRAINING` 清理许可，彻底消除 `DRAINING` 死锁；
  3. **`inc_seq()` 顺序修正（消除 UAF 与终态后写窗口）：** Publisher 一律执行 **`unlock(mutex) -> inc_seq(&chan_seq) -> end_commit(&permit)`**；
  4. **补齐 `ARCX_COORD_DESTROYED (6)` 枚举、`ACTIVE_COMMITS_MAX (0x1FFFFFFFu)`、`arcx_coord_commit_permit` 线性防双还令牌、Win32 `memcpy` 位模式转换与 `_Static_assert`、`inc_seq` 返回新值契约、macOS 休眠/条件变量可移植矩阵及真实时延非 SLA 统一措辞。**

---

## 1. 原生存储、可移植分工与私有头隔离

1. **私有头隔离：** 在严格私有的 [`src/libarcx/platform/platform.h`](src/libarcx/platform/platform.h) 中按 `#if defined(_WIN32)` 引入 `#ifndef WIN32_LEAN_AND_MEAN` + `<windows.h>` + `<string.h>`（`memcpy`），`#else` 引入 `<pthread.h>` + `<stdatomic.h>`；`include/arcx/*.h` 永远不得包含上述头文件（`T-SYNC-12`）。
2. **直接原生存储与非原子 `initialized`：** Win32 直接存储 `SRWLOCK native;` / `CONDITION_VARIABLE native;`；POSIX 直接存储 `pthread_mutex_t native;` / `pthread_cond_t native;`。**`uint8_t initialized` 为非原子字段**：`init`/`destroy`/`is_initialized` 必须在外部生命周期串行化下调用（Coordinator 经 `coord_ctrl` 状态门禁保障）。
3. **Coordinator 彻底废弃 CondVar 等待：** `cache_mutex` / `zip_gate_mutex` 仅允许通过 **`arcx_coord_mutex_lock_or_poison()`** 获取（禁阻塞 `mutex_lock()`）；Single-Flight / BudgetPool / ZIP Gate / Shutdown 全部采用 **无锁原子代际 `notify_seq` + 锁外单调切片休眠 `arcx_plat_wait_slice_ms()`**（**0 处调用 `arcx_plat_cond_*` / `pthread_cond_*` / `CONDITION_VARIABLE` / `SleepConditionVariableSRW`**）。通用 `arcx_plat_cond_*` 仅作低阶平台原语（`T-SYNC-04`–`09`、`T-SYNC-13G`）。
4. **标准标注：** `_Atomic` / `memory_order_seq_cst` 属 **ISO C11（ISO/IEC 9899:2011）**，而非 POSIX.1-2017（POSIX.1-2024 才对齐 C11/C17）。

---

## 2. 内部接口契约、Win32 位模式安全与错误传递

### 2.1 编译期静态断言与 Win32 无 UB 位模式转换（P1-07）

States `4 = ARCX_COORD_POISONED`（`UINT32_C(4) << 29 = 0x80000000u`）与 `5 = ARCX_COORD_QUARANTINED`（`UINT32_C(5) << 29 = 0xA0000000u`）会置位 bit 31。为消除 C11 `§6.5.7p4` 有符号左移 UB、`§6.5.7p5` 负 `LONG` 右移实现定义行为、`§6.3.1.3p3` 实现定义转换及 MSVC `/W4 /WX` / Clang `-Wsign-conversion` 警告，**强制规定所有移位/掩码均在 `uint32_t` 上完成，且 Win32 `LONG <-> uint32_t` 统一通过 `memcpy` 位模式转换**：

```c
/* Strictly internal: src/libarcx/platform/platform.h (NEVER expose in include/arcx/) */
#if defined(_WIN32)
typedef struct arcx_plat_atomic_u32 { volatile LONG raw; } arcx_plat_atomic_u32;
_Static_assert(sizeof(LONG) == sizeof(uint32_t) && sizeof(LONG) == 4,
               "Win32 LONG must be 32-bit");
_Static_assert(_Alignof(LONG) == 4,
               "Win32 Interlocked* requires 4-byte alignment");
_Static_assert(_Alignof(arcx_plat_atomic_u32) >= 4,
               "arcx_plat_atomic_u32 must be >= 4-byte aligned");
_Static_assert(_Alignof(SRWLOCK) >= sizeof(void *),
               "SRWLOCK must be naturally pointer-aligned");
_Static_assert(_Alignof(CONDITION_VARIABLE) >= sizeof(void *),
               "CONDITION_VARIABLE must be naturally pointer-aligned");

static inline LONG arcx_u32_to_win32_long(uint32_t v) {
    LONG out; memcpy(&out, &v, sizeof(out)); return out;
}
static inline uint32_t arcx_win32_long_to_u32(LONG v) {
    uint32_t out; memcpy(&out, &v, sizeof(out)); return out;
}
#else
typedef struct arcx_plat_atomic_u32 { _Atomic uint32_t raw; } arcx_plat_atomic_u32;
_Static_assert(sizeof(uint32_t) == 4 && _Alignof(arcx_plat_atomic_u32) >= 4,
               "POSIX atomic u32 must be 4-byte aligned");
#endif
```

- **禁止裸读/裸写：** 任何路径严禁直接读/写 `a->raw`（尤其在 Win32 ARM64 下，`volatile LONG` 读**不是** `seq_cst`！），仅允许通过下列辅助函数访问。
- **初始化前置：** 首次向其他线程发布包含 `arcx_plat_atomic_u32` 的结构前，POSIX 须经 `atomic_init(&a->raw, initial)`，Win32 经 `InterlockedExchange(&a->raw, arcx_u32_to_win32_long(initial))`。

### 2.2 原子辅助与同步原语精确原型

```c
/* Return-value contracts (ALL seq_cst on BOTH POSIX and Win32):
 *  - load_seq: NOT const on param (honest about Win32 InterlockedCompareExchange RMW; avoids -Wcast-qual / C11 6.7.3p6 UB).
 *              Note: LOCK CMPXCHG issues a cache-line RFO write-intent cycle; acceptable for cold/low-contention Coordinator.
 *  - cas_seq:  STRONG CAS. Returns 1 on success (updated to desired), 0 on failure (ALWAYS writes actual prev into *expected!).
 *  - inc_seq:  Returns the NEW (incremented, mod 2^32) value on BOTH POSIX and Win32. */
uint32_t arcx_plat_atomic_u32_load_seq(arcx_plat_atomic_u32 *a);
int      arcx_plat_atomic_u32_cas_seq(arcx_plat_atomic_u32 *a, uint32_t *expected, uint32_t desired);
uint32_t arcx_plat_atomic_u32_inc_seq(arcx_plat_atomic_u32 *a);

/* Init return postcondition invariant:
 *   0  -> OK (obj->initialized == 1; caller owns destroy)
 *  -1  -> CLEAN failure or confirmed rollback (obj == NULL or obj->initialized == 0; NO destroy needed)
 *  -2  -> STILL LIVE (pre-existing init==1, or *_init==0 then attr_destroy+rollback failed; init==1 kept!) */
#define ARCX_PLAT_INIT_OK                        0
#define ARCX_PLAT_INIT_ERR_CLEAN                (-1)
#define ARCX_PLAT_INIT_ERR_LIVE_ROLLBACK_FAILED (-2)

typedef enum arcx_plat_trylock_result {
    ARCX_PLAT_TRYLOCK_ACQUIRED =  0, /* Exclusively acquired; caller 100% owns unlock; errno=0 */
    ARCX_PLAT_TRYLOCK_BUSY     =  1, /* Held by another owner (or self on NORMAL); NOT acquired; errno=0 */
    ARCX_PLAT_TRYLOCK_ERROR    = -1  /* Precheck invalid or POSIX non-EBUSY error; NOT acquired */
} arcx_plat_trylock_result;

typedef enum arcx_plat_wait_result {
    ARCX_PLAT_WAIT_SIGNALED       =  0, /* Mutex 100% re-acquired; errno=0 */
    ARCX_PLAT_WAIT_TIMEOUT        =  1, /* Mutex 100% re-acquired; errno=0 */
    ARCX_PLAT_WAIT_ERROR_PRECHECK = -1, /* OS wait NOT called; mutex STILL HELD */
    ARCX_PLAT_WAIT_ERROR_NATIVE   = -2  /* OS wait returned non-timeout error; mutex INDETERMINATE */
} arcx_plat_wait_result;

/* Internal secondary diagnostic accessor (thread-local or per-call out slot; cleared on entry) */
typedef struct arcx_plat_sync_diag {
    int32_t primary_err;
    int32_t secondary_attr_destroy_err; /* Non-zero only on POSIX double-failure or rollback */
    uint8_t attr_cleanup_unconfirmed;   /* 1 if cleanup attr_destroy returned non-zero */
    uint8_t reserved[3];
} arcx_plat_sync_diag;

void arcx_plat_thread_yield(void); /* POSIX: sched_yield(); Win32: SwitchToThread() */
/* Monotonic sleep slice [0..60000 ms]:
 *   0       -> yields via arcx_plat_thread_yield(), returns 0 (errno=0)
 *   1..60000-> sleeps >= requested (EINTR on POSIX returns 0 early for prompt poison/cancel check, errno=0)
 *   >60000  -> returns -1 (errno=EINVAL / SetLastError(ERROR_INVALID_PARAMETER)) WITHOUT sleeping
 *   OS err  -> returns -1 (errno=saved_rc on POSIX clock_nanosleep; Win32 Sleep returns void)
 * NOTE: Called UNLOCKED — never sets mutex INDETERMINATE! */
int  arcx_plat_wait_slice_ms(uint32_t slice_ms);
```

### 2.3 POSIX / Win32 原子与休眠错误传递总表（含 macOS 可移植矩阵）

| 操作 / API 类别 | POSIX / Linux / FreeBSD | macOS (`__APPLE__`, 延期 `OPEN-03`) | Windows (Vista+ x64/ARM64) | TLS 错误清理契约 |
|---|---|---|---|---|
| **直接返回 `rc` 类** (`pthread_*`, `clock_nanosleep`) | 返回 `0` 或正整数错误码（**绝不写 `errno`**） | 无 `clock_nanosleep` & `pthread_condattr_setclock`；休眠改用 `nanosleep`（`-1`+`errno`）或 `mach_wait_until`，低阶 cond 改用 `pthread_cond_timedwait_relative_np` | 无适用（Win32 `TryAcquireSRWLockExclusive` 返 `BOOLEAN` 从不设 `LastError`；`Sleep` 返 `void`） | 失败：清理后显式写 **`errno = saved_rc`**；成功/非错误结果（`ACQUIRED`/`BUSY`/`SIGNALED`/`TIMEOUT`/`EINTR` 早退 `0`/`yield` `0`）：显式写 **`errno = 0`** |
| **写 `errno` 类** (`clock_gettime`, macOS `nanosleep`, `sched_yield`) | 返 `-1` 并置 `errno` | 同左 | `QPF`/`QPC` 仅 `FALSE` 时保留 `GetLastError()`（非 API 失败须先 `SetLastError(0)`） | 失败即刻保存 `saved_errno = errno`；`clock_gettime` 兜底 `EIO` |
| **前置校验失败** | `NULL`/`!initialized`/`slice_ms > 60000u`/`timeout_ms > 60000u` | 同左 | 同左 | POSIX 置 `errno = EINVAL`；Win32 置 `SetLastError(ERROR_INVALID_PARAMETER)` |
| **Win32 `TryAcquireSRWLockExclusive`** | — | — | 非 `0` = `ACQUIRED`，`0` = `BUSY`（**绝不读 `GetLastError()`**） | `ARCX_PLAT_TRYLOCK_ERROR` 在 Win32 **仅**源于前置校验失败 |

*(注：`platform_posix.c:63` 当前 `arcx_plat_atomic_flag_clear_seq` 仍为 `memory_order_release`、`platform_win32.c:75-112` 非 API 失败分支未清 `SetLastError(0)` 且 `else` 分支 `rem_ns` 未钳制 `999,999,999ULL`——均已登记于前置实现轮次同步修复，本轮零 `.c`/`.h` 修改。)*

### 2.4 `arcx_plat_wait_slice_ms` 与实际时延声明（P1-06 统一措辞）
- **`<= 5 ms` 仅是请求休眠切片参数（requested slice），绝非 POSIX 或 Windows 的无条件实时唤醒保证！**
- POSIX `clock_nanosleep(CLOCK_MONOTONIC, 0, &req, NULL)` 仅保证**至少**休眠请求时长（排除 `EINTR`），受 timer slack、CFS 调度与 VM 抢占影响；Windows `Sleep(slice_ms)` 受默认约 **`15.625 ms`** 系统定时器中断粒度与调度队列影响。
- **`T-SYNC-10` / `T-BM-13d` 一律严禁将 `<= 5 ms` 或 `<= 30 ms` 作为无条件 SLA 或硬性通过门槛**；必须真实记录测试环境（OS/CPU/timer 分辨率/负载）与 **`min / p50 / p95 / max`** 实测分布。
- `clock_nanosleep` 传入 `rmtp = NULL`；信号风暴持续 `EINTR` 时外层循环仍受单调 `deadline` / `ARCX_COORD_LOCK_MAX_WAIT_MS` 有界约束。

---

## 3. POSIX / Windows 生命周期与 `attr_destroy` 收口

### 3.1 POSIX `pthread_*_init` 回滚与双重失败（精确对齐 IEEE Std 1003.1-2017）
1. **标准明文规定（POSIX.1-2017）：**
   - `pthread_mutexattr_destroy()` / `pthread_condattr_destroy()` 成功返 `0`，失败直接返回错误号（不设 `errno`）；
   - 使用已成功销毁的属性对象（未重 `*_init`）或销毁未初始化/非法属性对象均为 **UB**；
   - `pthread_*_destroy` 对忙锁/忙条件变量的 `EBUSY` 探测在 POSIX.1-2017 属可选实现质量（may fail），不能替代 `DRAINING` 排空保证；
   - `PTHREAD_MUTEX_NORMAL` 未持有或重复 `unlock()` 为 **UB**（不保证 `EPERM`）；同线程 `pthread_mutex_trylock` 对已持有 `NORMAL` 锁立刻返回 `EBUSY`（不死锁）；
   - `pthread_*_init` 成功后，再销毁 `attr` 不影响已初始化的原生对象；标准**未保证** `attr_destroy` 失败时内部资源已释放或重试销毁安全。
2. **ARCX 自选防御策略（明确与标准分开）：**
   - **情况 A/B（`*_init == 0` 成功后 `attr_destroy` 返 `rc_ad != 0`）：** ARCX 选择 fail-closed 回滚（标准并未宣告原生对象失效）。立即置 `obj->initialized = 1`，调 `rc_del = pthread_*_destroy(&obj->native)`：
     - `rc_del == 0`（分支 A）-> 确认已回收，清 `obj->initialized = 0`，`errno = rc_ad`，返 `ARCX_PLAT_INIT_ERR_CLEAN (-1)`；
     - `rc_del != 0`（分支 B，如 `EBUSY`）-> **保留 `obj->initialized = 1`**，`errno = rc_del`，同时将 `rc_ad` 写入 `arcx_plat_sync_diag.secondary_attr_destroy_err`，返 `ARCX_PLAT_INIT_ERR_LIVE_ROLLBACK_FAILED (-2)`。
   - **情况 C（主 `settype`/`setclock`/`*_init` 失败返 `saved_primary_rc`，紧接清理 `attr_destroy` 亦返 `rc_ad != 0` 双重失败）：** **禁止 `(void)pthread_*attr_destroy(&attr)` 吞错并宣称“完全清理”**；将栈上局部 `attr` 隔离废弃（`ATTR_CLEANUP_UNCONFIRMED`），**绝不二次调用 `attr_destroy`**（ARCX 防御策略），保持 `obj->initialized = 0`（`native` 未建），保留主错误 `errno = saved_primary_rc` 返 `-1`，并在 `arcx_plat_sync_diag` 记录 `secondary_attr_destroy_err = rc_ad` 与 `attr_cleanup_unconfirmed = 1`，如实披露特定 libc 下潜在属性资源无法确认回收风险。
   - **情况 D（`attr_init` 本身失败）：** 调 `attr_destroy` **`0` 次**，保持 `obj->initialized = 0`，`errno = rc`，返 `-1`。

### 3.2 Windows `SRWLOCK` / `CONDITION_VARIABLE` 生命周期
- 无 Win32 `Destroy*` syscall、无 `EBUSY` 探测；**严禁依赖内部内存布局，严禁在通用 `destroy` 中调用 `memset`/`ZeroMemory`/`RtlZeroMemory` 原始清零**；
- 仅在外部确证全部持有者与等待者退出后清 `initialized = 0`；再次使用**必须**调用官方 `InitializeSRWLock` / `InitializeConditionVariable`。

---

## 4. `coord_ctrl` 打包状态机、原子操作原型与报告发布决定

### 4.1 统一状态编码与生命周期图（P1-01 & P1-09）

彻底修复第五轮 `DESTROYED` 缺失枚举值的缺陷，**3-bit 状态域编码 `0..6`（保留 `7`）**：

```c
#define ARCX_COORD_STATE_SHIFT         29u
#define ARCX_COORD_STATE_MASK          UINT32_C(0xE0000000)
#define ARCX_COORD_COMMIT_MASK         UINT32_C(0x1FFFFFFF)
#define ARCX_COORD_ACTIVE_COMMITS_MAX  ARCX_COORD_COMMIT_MASK /* 2^29 - 1 = 536,870,911 */

typedef enum arcx_coord_state {
    ARCX_COORD_UNINIT      = 0u, /* Never initialized */
    ARCX_COORD_ACTIVE      = 1u, /* Healthy: accepts new work & commits */
    ARCX_COORD_DRAINING    = 2u, /* Shutdown: rejects new work; allows ACTIVE|DRAINING cleanup permits */
    ARCX_COORD_POISONING   = 3u, /* Poison triggered while commits > 0; rejects all new permits/reads/publishes */
    ARCX_COORD_POISONED    = 4u, /* Terminal (0x80000000u): commits == 0 forever; NO destroy, NO re-init */
    ARCX_COORD_QUARANTINED = 5u, /* Terminal (0xA0000000u): Shutdown BUSY/clock-err; NO destroy, NO re-init */
    ARCX_COORD_DESTROYED   = 6u  /* Cleanly destroyed (0xC0000000u): commits == 0; may reset only via explicit re-init */
    /* 7u (0xE0000000u) reserved / invalid invariant sentinel */
} arcx_coord_state;

#define ARCX_COORD_PACK(st, cnt) \
    ((((uint32_t)(st)) << ARCX_COORD_STATE_SHIFT) | ((uint32_t)(cnt) & ARCX_COORD_COMMIT_MASK))
#define ARCX_COORD_GET_STATE(v)   (((uint32_t)(v)) >> ARCX_COORD_STATE_SHIFT)
#define ARCX_COORD_GET_COMMITS(v) (((uint32_t)(v)) & ARCX_COORD_COMMIT_MASK)
```

- **终态不可恢复与存储释放规则（P1-09）：**
  - `POISONED (4)` 与 `QUARANTINED (5)` **均严格持续至进程退出**，禁止重新初始化、禁止调用 `pthread_*_destroy`、禁止释放 Coordinator 宿主内存；
  - `QUARANTINED` 下若保留 `active_commits > 0`：禁止新 `begin_commit()`（含清理），但允许既已持许可线程经 `end_commit()` 将计数归零（保持 `QUARANTINED`），`latch_poison()` 在 `QUARANTINED` 下为无操作（返回 `ALREADY_QUARANTINED`）；
  - `DESTROYED (6)` 仅在 `DRAINING` 确证 `commits == 0 && in_flight == 0 && zip_gate_waiters == 0` 且所有原生 OS `destroy == 0` **之后**置位；仅 `UNINIT (0)` / `DESTROYED (6)` 允许由调用方释放宿主存储或显式重新初始化；
  - **为什么 Quarantine 后旧 `report` 依然安全可读？** 因为每个已交付的 `arcx_capability_report` 在构造时已将后端元数据、能力条目、指纹与诊断串全部深拷贝入自身私有不可变内存池（[`P1_03_02_API_APPROVAL.md`](P1_03_02_API_APPROVAL.md) §3 #3），与 Coordinator 结构体、锁及缓存表**零指针共享**，可独立只读及 `arcx_capability_report_free()`。

```mermaid
stateDiagram-v2
    [*] --> UNINIT: "(0, 0)"
    UNINIT --> ACTIVE: "init_activate CAS (0,0)->(1,0)"
    ACTIVE --> ACTIVE: "begin/end commit (c <-> c+/-1, c < MAX)"
    ACTIVE --> DRAINING: "begin_drain CAS (1,c)->(2,c)"
    ACTIVE --> POISONED: "latch_poison CAS (1,0)->(4,0)"
    ACTIVE --> POISONING: "latch_poison CAS (1,c>0)->(3,c)"
    DRAINING --> DESTROYED: "commits==0 & drained & destroy==0 -> mark_destroyed (2,0)->(6,0)"
    DRAINING --> POISONED: "latch_poison CAS (2,0)->(4,0)"
    DRAINING --> POISONING: "latch_poison CAS (2,c>0)->(3,c)"
    DRAINING --> QUARANTINED: "try_quarantine CAS (2,c)->(5,c)"
    POISONING --> POISONED: "last end_commit CAS (3,1)->(4,0)"
    POISONED --> POISONED: "Terminal until process exit (NO destroy, NO re-init)"
    QUARANTINED --> QUARANTINED: "Terminal until process exit (NO destroy, NO re-init)"
    DESTROYED --> UNINIT: "Explicit caller storage free / fresh re-init"
```

### 4.2 线性提交许可令牌与全部原子操作原型（P1-01 & P1-02）

```c
/* Linear stack-scoped permit: prevents double end_commit() and non-owner decrement! */
typedef struct arcx_coord_commit_permit {
    struct arcx_backend_coordinator *owner;
    uint8_t active; /* Set to 1 ONLY by successful begin_commit; cleared once by end_commit */
    uint8_t reserved[7];
} arcx_coord_commit_permit;

typedef enum arcx_coord_ctrl_rc {
    ARCX_COORD_CTRL_OK                  =  0,
    ARCX_COORD_CTRL_ERR_DRAINING        = -1,
    ARCX_COORD_CTRL_ERR_POISONED        = -2, /* Covers POISONING and POISONED */
    ARCX_COORD_CTRL_ERR_QUARANTINED     = -3,
    ARCX_COORD_CTRL_ERR_NOT_ACTIVE      = -4, /* UNINIT or DESTROYED */
    ARCX_COORD_CTRL_ERR_COMMIT_OVERFLOW = -5, /* commits == ACTIVE_COMMITS_MAX (0x1FFFFFFF) */
    ARCX_COORD_CTRL_ERR_INVALID_PERMIT  = -6, /* NULL / inactive / wrong owner (double end_commit) */
    ARCX_COORD_CTRL_ERR_UNDERFLOW       = -7, /* commits == 0 or invalid state in end_commit */
    ARCX_COORD_CTRL_ERR_ALREADY_STATE   = -8  /* Idempotent no-op (e.g. poison while already POISONED/QUARANTINED) */
} arcx_coord_ctrl_rc;

/* allow_draining == 0: ACTIVE-only permit (new work: cache write, probe_epoch++, new in_flight, budget+=, zip acquire).
 * allow_draining == 1: ACTIVE|DRAINING cleanup permit (own in_flight remove, budget-=, zip release, waiter--).
 * BOTH strictly reject POISONING, POISONED, QUARANTINED, UNINIT, DESTROYED and commits == ACTIVE_COMMITS_MAX! */
arcx_coord_ctrl_rc arcx_coord_begin_commit(
    struct arcx_backend_coordinator *c, int allow_draining, arcx_coord_commit_permit *out_permit);
/* Validates permit->active==1 && permit->owner==c, clears permit->active=0, checks c>0 and valid state,
 * CAS decrements c; if (state==POISONING && c==1) atomically promotes (POISONED, 0). Returns observed post-state. */
arcx_coord_ctrl_rc arcx_coord_end_commit(
    struct arcx_backend_coordinator *c, arcx_coord_commit_permit *permit, uint32_t *out_post_state);

arcx_coord_ctrl_rc arcx_coord_latch_poison(struct arcx_backend_coordinator *c);   /* (ACTIVE|DRAINING,c)->(c?POISONING:POISONED,c) */
arcx_coord_ctrl_rc arcx_coord_publish_gate(struct arcx_backend_coordinator *c);   /* Wait-free load_seq == ACTIVE (Option B) */
arcx_coord_ctrl_rc arcx_coord_init_activate(struct arcx_backend_coordinator *c);  /* CAS (UNINIT,0)->(ACTIVE,0) */
arcx_coord_ctrl_rc arcx_coord_begin_drain(struct arcx_backend_coordinator *c);    /* CAS (ACTIVE,c)->(DRAINING,c) */
arcx_coord_ctrl_rc arcx_coord_try_quarantine(struct arcx_backend_coordinator *c); /* CAS (DRAINING,c)->(QUARANTINED,c), NEVER blind store! */
arcx_coord_ctrl_rc arcx_coord_mark_destroyed(struct arcx_backend_coordinator *c); /* CAS (DRAINING,0)->(DESTROYED,0) */
```

- **10 条退出路径统一清理铁律（P1-02）：** 未来 C 实现必须在持有 `arcx_coord_commit_permit` 的作用域内**采用单一 `cleanup:` 出口标签（禁止分散 `return`）**，保证在正常完成、L4 失败、OOM、Cancel、Deadline、POSIX Sleep 错、Win32 Trylock 错、Poisoning、Shutdown、参数错全部 10 条路径下：**每次成功的 `begin_commit()` 恰好对应一次 `end_commit()`**（未取得许可时 `permit.active == 0` 自动跳过），绝无遗漏、重复、计数泄漏或非持有者归还。

### 4.3 P0-01 正式技术决定：采纳 **方案 B（`publish_gate()` 为报告发布唯一逻辑线性化点）**

- **对比结论：** 若强行将 `*out_report = built_report` 裹入 `active_commits`（方案 A），要么在 `POISONING` 后产生 `return OK` 仍晚于 `T_poisoned_terminal` 的矛盾，要么导致 `*out_report` 先写非空再回滚置 `NULL` 的冗余双写并拖延终态推进。
- **正式采纳方案 B（Herlihy-Wing 线性化语义）：**
  1. **共享 Coordinator 状态零写入不变量：** 由 `begin_commit()`..`end_commit()` 物理保证在终态 `T_poisoned_terminal`（`coord_ctrl == (POISONED, 0)`）之后绝对零共享状态写入；
  2. **报告交付逻辑线性化点 `T_publish`：** 唯一定位为 **`arcx_coord_publish_gate()`** 中 `arcx_plat_atomic_u32_load_seq(&coord_ctrl)` 的执行时刻；
  3. **精确先后顺序语义：** 函数入口第一行置 `*out_report = NULL`；构造完完全自包含、不可变且与 Coordinator 零指针共享的私有 `built_report` 后调 `publish_gate()`：
     - 若 `T_publish` 在全序 `S` 中见 `state != ACTIVE`（`POISONING`/`POISONED`/`QUARANTINED`/`DRAINING`）：**释放 `built_report`，绝不修改 `*out_report`（恒为 `NULL`）**，返 `ARCX_STATUS_ERROR`；
     - 若 `T_publish` 在全序 `S` 中见 `state == ACTIVE`：**即在逻辑上已严格线性化于 `T_poison_req` 之前**；此后即便物理执行 `*out_report = built_report;` 与 `return ARCX_STATUS_OK` 时并发线程已到达 `POISONED`，输出的是完全独立的合法不可变快照，**零触碰任何共享 Coordinator 内存**。

### 4.4 全部 14 个共享/局部字段写入保护审计矩阵（Part 3 准出标准）

| # | 字段 | 保护对象 | 允许读路径 | 允许写路径 | `POISONING` 后可写？ | 需 `begin/end_commit`？ | `POISONED` 清理白名单 & UAF 安全性 |
|---:|---|---|---|---|---|---|---|
| 1 | `runtime_fingerprint` | `cache_mutex` | `ACTIVE` 持锁 | L2 漂移刷新（持锁） | 否（仅在先已准入许可内收尾） | **是（`ACTIVE`-only）** | 禁清理修改；随宿主滞留进程退出 |
| 2 | `probe_epoch` | `cache_mutex` | `ACTIVE` 持锁 | `FORCE_REPROBE` 过检后（持锁） | 否（先准入可收尾） | **是（`ACTIVE`-only）** | 不可回滚；禁在 `POISONED` 后改写 |
| 3 | Capability cache | `cache_mutex` | `ACTIVE` 持锁 | insert/invalidate/evict（持锁） | 否（先准入可收尾） | **是（`ACTIVE`-only）** | 禁在 `POISONED` 下回收（防悬空读） |
| 4 | `in_flight` slots | `cache_mutex` | `ACTIVE\|DRAINING` 持锁 | 建槽 (`ACTIVE`) / 删己槽 (`ACTIVE\|DRAINING`) | 否 | **是（建=`ACTIVE`，删=`ACTIVE\|DRAINING`）** | 禁在 `POISONED` 下碰锁修改 |
| 5 | `active_probe_budget_bytes` | `cache_mutex` | `ACTIVE\|DRAINING` 持锁 | 预留 (`ACTIVE`) / 归还 (`ACTIVE\|DRAINING`) | 否 | **是（增=`ACTIVE`，减=`ACTIVE\|DRAINING`）** | 禁在 `POISONED` 下碰锁修改 |
| 6 | `zip_gate_busy` | `zip_gate_mutex` | `ACTIVE\|DRAINING` 持锁 | 获取 `0->1` (`ACTIVE`) / 释放 `1->0` (`ACTIVE\|DRAINING`) | 否 | **是（取=`ACTIVE`，释=`ACTIVE\|DRAINING`）** | 禁在 `POISONED` 下碰锁修改 |
| 7 | `zip_gate_waiters` | `zip_gate_mutex` | `ACTIVE\|DRAINING` 持锁 | `++` (`ACTIVE`) / `--` (`ACTIVE\|DRAINING`) | 否 | **是（增=`ACTIVE`，减=`ACTIVE\|DRAINING`）** | 禁在 `POISONED` 下碰锁修改 |
| 8 | `shutting_down` | **已废弃删除** | — | — | — | — | 已由 `coord_ctrl` 的 `ARCX_COORD_DRAINING` 完全取代（全仓 0 引用） |
| 9 | `coord_ctrl` | 无锁原子 | 全路径 `load_seq` | 仅限 7 个 `seq_cst` CAS 函数 | 是（`end_commit` 归零晋升 `POISONED`） | 自身即准入载体 | 永不释放（滞留至进程退出） |
| 10 | `sf_budget_seq` | 无锁原子 | 全路径 `load_seq` | **仅限 `unlock` 后且 `end_commit` 前** `inc_seq`（含 `epoch++`/删槽/还预算） | 仅限已持有 `active_commits>0` 的收尾路径 | **间接受保于 `active_commits>0`（防 `DESTROYED` UAF！）** | 无堆内存；随宿主存储生命周期 |
| 11 | `zip_gate_seq` | 无锁原子 | 全路径 `load_seq` | **仅限 `unlock` 后且 `end_commit` 前** `inc_seq` | 同上 | **间接受保于 `active_commits>0`** | 同上 |
| 12 | `drain_seq` | 无锁原子 | `DRAINING` `load_seq` | **仅限 `unlock` 后且 `end_commit` 前**，当 `in_flight`/`waiters`/`budget` 归 0 时 `inc_seq` | 同上 | **间接受保于 `active_commits>0`** | 同上 |
| 13 | `built_report` | 线程独占 | 构造线程 | 构造线程 | 是（线程私有） | 否（非共享内存） | 失败/毒化时由本线程独占释放，0 UAF |
| 14 | `*out_report` | 调用方独占 | 调用方 | 仅入口置 `NULL` 与 `publish_gate()==ACTIVE` 后赋值 | 仅当 `T_publish < T_poison_req`（方案 B） | 否（私有交付，线性化于 `publish_gate()`） | 已交付快照零引用 Coordinator，随时安全读/释放 |

### 4.5 POSIX C11 与 Win32 原子操作精确对照及内存同步关系（P1-08）

| 逻辑操作 | POSIX C11（`ISO/IEC 9899:2011 §7.17.3`） | Windows（Vista+ x64/ARM64） | 同步关系与说明 |
|---|---|---|---|
| **`load_seq(a)`** | `atomic_load_explicit(&a->raw, memory_order_seq_cst)` | `arcx_win32_long_to_u32(InterlockedCompareExchange(&a->raw, 0, 0))` | 全屏障进入全局全序 `S`（§7.17.3p6）；非 `const` 参数防 `-Wcast-qual` |
| **`cas_seq(a, &exp, des)`** | `atomic_compare_exchange_strong_explicit(&a->raw, exp, des, seq_cst, seq_cst)` | `LONG p = InterlockedCompareExchange(&a->raw, u2l(des), u2l(*exp));` 失败时必写 **`*exp = l2u(p);`** | 强 CAS，全屏障参与 `S` 与释放序列链（§7.17.3p4） |
| **`inc_seq(a)`** | `atomic_fetch_add_explicit(&a->raw, 1u, memory_order_seq_cst) + 1u` | `arcx_win32_long_to_u32(InterlockedIncrement(&a->raw))` | **双端统一返回自增后的新值**（mod $2^{32}$） |
| **普通 Mutex** | `pthread_mutex_trylock` / `pthread_mutex_unlock` | `TryAcquireSRWLockExclusive` / `ReleaseSRWLockExclusive` | **不在全局 `S` 内**，提供 acquire/release `synchronizes-with` 边（`unlock_P -sw-> lock_W` 保障 `seen_seq -hb-> inc_seq`） |

---

## 5. `notify_seq` 无锁等待、丢失唤醒证明、32-bit 回绕与 Shutdown `5000 ms`

### 5.1 关键顺序修正：**`unlock(mutex) -> inc_seq(&chan_seq) -> end_commit(&permit)`**
将 `inc_seq(&chan_seq)` 提前至 `end_commit(&permit)` **之前**（`active_commits >= 1` 期间）：彻底堵死 `end_commit()` 后 Shutdown 立即判定 `commits == 0` 销毁并释放宿主内存导致 `inc_seq()` **UAF** 以及在终态 `POISONED` 后继续写 `notify_seq` 的窗口！必须触发 `inc_seq` 的全部事件：`probe_epoch++`、`in_flight` 完成或故障/取消/超时/OOM 回滚删除、`active_probe_budget_bytes` 归还、`zip_gate_busy` 释放、`in_flight`/`zip_gate_waiters`/`budget` 归零时递增 `drain_seq`。

### 5.2 七类交错无永久丢失唤醒证明（P1-04）
Waiter：`lock_or_poison(m)` -> 查 `pred` -> 读 `seen = load_seq(&chan_seq)` -> `unlock(m)` -> 循环 `{ 查 coord_ctrl (非 ACTIVE 则按规则退出，含 QUARANTINED/POISONING/POISONED/UNINIT/DESTROYED); 若 load_seq(&chan_seq) != seen 则 break; 查 cancel/deadline; wait_slice_ms(<=5 ms); }` -> `lock_or_poison(m)` -> 重检 `pred`。

- **A（P 在 W 读 `seen` 前改 `pred`）：** `unlock_P -sw-> lock_W` 使 W 在首检即见 `pred == true`，不休眠。
- **B（W `unlock` 后、比较 `seq` 前 P 改完 `pred` 并 `inc_seq`）：** `seen -hb-> inc_seq`，W 立即观察到 `chan_seq != seen`，无需休眠即重拿锁。
- **C（W 比较 `seq` 后、进入 `sleep` 前 P 改完 `pred` 并 `inc_seq`）：** 无边沿阻塞原语；W 完成一次有限 `wait_slice_ms` 切片（多睡一个切片，非丢信），醒来必见 `chan_seq != seen` 并重拿锁。
- **D（W 休眠期间 P 改完 `pred` 并 `inc_seq`）：** 休眠自然结束即见 `chan_seq != seen`；即使 `POISONED` 并发发生亦优先无锁退出不碰 Mutex。
- **E（多 P 连续改 `pred`）：** W 醒来重获锁必重检 `pred`；若仍为 `false`，**必须刷新 `seen = load_seq(&chan_seq)`** 后方可再睡。
- **F（多 W 同时醒来 / 惊群被抢）：** 未抢到资源的 W2 在锁内见 `pred == false` 并刷新 `seen`，安全进入下一切片，零饥饿死锁。
- **G（P 自身取消 / 失败 / 系统错）：** 健康取消/失败路径仍按清理许可删槽/还预算并 `inc_seq`；致命错调用 `latch_poison()`，所有 W 在下轮首检 `coord_ctrl` 零锁退出。

### 5.3 32-bit `notify_seq` 回绕与 ABA 分析（P1-05）
- 三个独立计数域（`sf_budget_seq`、`zip_gate_seq`、`drain_seq`）彼此物理隔离，不共用计数器，杜绝跨域误唤醒；
- 全比较使用 **`!=`**（绝不用 `<` / `>`）；POSIX 无符号 `uint32_t` 回绕按 C11 `§6.2.5p9` 良定义，Win32 经 `arcx_win32_long_to_u32(InterlockedIncrement(...))` 位模式无符号解释（`0x7FFFFFFF -> 0x80000000 -> ... -> 0xFFFFFFFF -> 0x00000000`）；
- 在一个 `5 ms` 请求切片内发生完整 $2^{32} \approx 4.29 \times 10^9$ 次自增需 **`~8.59 × 10^{11} inc/s`**（锁+CAS+自增现实极限 $< 2 \times 10^7\text{ inc/s}$，理论下界 $\ge 215\text{ s}$）。即使极端 VM 暂停触发精准 ABA 相等，Option B **自愈**：先检查 `coord_ctrl`/deadline，最多再睡 1 个切片即退出/重试（绝不像 `futex` 永久挂死），故 32-bit 完全足够（覆盖于 **`T-SYNC-13I`**）。

### 5.4 `arcx_coord_mutex_lock_or_poison()` 与 `Shutdown 5000 ms` 全路径契约（P1-10）
- 单轮退避 `ARCX_LOCK_BACKOFF_SLICE_MS = 1u`（前 4 次 `yield`） vs 总等待上限 `ARCX_COORD_LOCK_MAX_WAIT_MS = 5000u`；`BUSY` 退避循环与 Wait Slice 循环**均检查 `{POISONING, POISONED, QUARANTINED, UNINIT, DESTROYED}`**（含全部非法终态！）。
- **`Shutdown / Teardown`（`opt_ctx == NULL`，总上限 `ARCX_COORD_SHUTDOWN_WAIT_MAX_MS = 5000u`，单轮休眠请求 `5u ms`）：**
  1. **入口获取单调时钟：** 若 `monotonic_now_ns() == 0` 或后续 `now < start`（单调时钟错误）-> **立刻 fail-closed**：调用 `try_quarantine()` 置 `QUARANTINED`（禁调 `pthread_*_destroy`），返 `ARCX_STATUS_ERROR (ARCX_ERR_INTERNAL)`；
  2. **OS 调度超限：** 每次醒来立即比对真实单调流逝时长 `>= 5000 ms`（不假设精确 1000 轮 `5 ms`！）；
  3. **健康 `DRAINING` 归零：** `commits == 0 && in_flight == 0 && zip_gate_waiters == 0` 且原生 `destroy == 0` -> `mark_destroyed()` 置 `DESTROYED (6)`，返 `ARCX_STATUS_OK`；
  4. **遇 `POISONING` / `POISONED` / `TRYLOCK_ERROR` / 休眠 OS 错：** 立刻停止排空、跳过 `destroy`（滞留 Quarantine），返 `ARCX_STATUS_ERROR (ARCX_ERR_INTERNAL)`；
  5. **健康 `BUSY` 锁超时或排空达 `5000 ms`：** 经 `try_quarantine()` CAS 置 `QUARANTINED (5)`（**绝不强行覆盖并发 `POISONING`/`POISONED`，绝不强行销毁活跃同步对象**），返 `ARCX_STATUS_ERROR (ARCX_ERR_BUSY)`。

---

## 6. 最终同步原语关系总表

| 对象 | 保护内容 / 职责 | 许可与获取 | 严禁操作 |
|---|---|---|---|
| **`cache_mutex`** | `runtime_fingerprint`、`probe_epoch`、cache、`in_flight`、`active_probe_budget_bytes` | `lock_or_poison` + `begin/end_commit`（新写 `ACTIVE`，清理 `ACTIVE\|DRAINING`） | 禁阻塞 `lock`、禁持锁 L4/睡眠、禁嵌套 `zip_gate_mutex`、禁绕过提交许可写字段 |
| **`zip_gate_mutex`** | `zip_gate_busy`、`zip_gate_waiters` | `lock_or_poison` + `begin/end_commit`（取/增 `ACTIVE`，释/减 `ACTIVE\|DRAINING`） | 禁阻塞 `lock`、禁持锁 ZIP L4/睡眠、禁嵌套 `cache_mutex` |
| **`coord_ctrl`** | `[state:3 \| active_commits:29]` (`0..6`, `7` 保留) | 7 个 `seq_cst` CAS/load 函数（Win32 `memcpy` 位转） | 禁裸访问 `raw`、禁 `state` 与 `commits` 溢出/下溢、禁双还许可 |
| **`sf_budget_seq` / `zip_gate_seq` / `drain_seq`** | 三个物理隔离的无锁通知代际 | `unlock` 后且 `end_commit` 前 `inc_seq`；锁外 `load_seq` + `wait_slice_ms` | 禁共用计数器、禁 `<`/`>` 比较、禁省略 `inc_seq` 触发 |
| **`arcx_context.cancel_flag`** | 跨线程取消原子位 | `set_release` / `load_acquire` / `clear_seq(seq_cst)` | 无任何 OS 锁 |
