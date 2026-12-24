# ARCX `P1-03-02` 跨平台同步原语与协调器并发协议设计规范（第七轮终审修订版）

- **状态：** `PROPOSED_FOR_PREREQUISITE_REVIEW`（**仅设计文档修订，本轮不修改任何 `.c` / `.h` 源码，维持 `30/30` 导出符号、`ARCX_API_FROZEN == 0`、`API APPROVAL = PENDING_APPROVAL`、`PLATFORM SYNC C = NOT STARTED`、`BACKEND MANAGER C = NOT STARTED`**）
- **目标分支：** `phase1-p1-03-02-prerequisites`（第七轮基于第六轮基线 `1c9bf13e8a6e4d59394115da744633b06caf5af8`，汇总 4 个并行独立审查 Subagents `Agent A/B/C/D` 全部 **`REJECTED`** 意见统一修订；**基线 `1c9bf13` 已被四路独立审查一致驳回，本修订稿须待外部独立审查方复核，不得自行宣布获准开工**）
- **归属层：** 内部平台适配层 [`src/libarcx/platform/platform.h`](src/libarcx/platform/platform.h)、`platform_posix.c`、`platform_win32.c` 与未来内部 Coordinator（**严禁暴露至 `include/arcx/` 公共头与导出表**）
- **第七轮正式定案要点：**
  1. **P0-01 正式决定 — Commit Permit 采纳方案 A（严格线程私有栈上 Permit）：** 正式撤回第六轮关于 C11 “不可复制线性令牌” 的夸大表述；增加 `kind`（`NONE` / `ACTIVE` / `CLEANUP`）、强制 `ARCX_COORD_COMMIT_PERMIT_INIT` 初始化、`begin_commit()` 拒重入不覆盖活跃令牌、`end_commit()` 仅在校验 `owner == c` 通过后清零 `active`、可选 `#if !defined(NDEBUG)` 调试期线程 ID 检查；完整证明 **12 条路径** 的 *exactly-once* 语义与异常退出 fail-closed（`QUARANTINED` / 滞留 `POISONING`）。
  2. **P0-02 正式决定 — 提升 `7u` 为 `ARCX_COORD_FINALIZING = 7u` + 分层混合入口保护（内部 Option B1 + 外部 Option A）：** `begin_commit()..end_commit()` 严格包裹每一处 `lock_or_poison()`、`initialized` 访问及 Waiter `load_seq(&chan_seq)`；`Shutdown` 在销毁原生 Mutex 前**必先赢取 `CAS((DRAINING, 0) -> (FINALIZING, 0))`**，彻底堵死 `trylock(destroyed)`、非原子 `initialized` 竞争与 `POISONED` 下已销毁锁反转；同时明确 **`DESTROYED (6)` 仅证内部排空，释放宿主内存 `free(c)` 与 `DESTROYED -> UNINIT` 重初始化仍强制要求外部生命周期串行化（Option A）**。
  3. **P0-02.1 完整 5 字段 Shutdown Quiescence 谓词 & 固定销毁序：** 补齐被第六轮遗漏的 **`active_probe_budget_bytes == 0`** 与 **`zip_gate_busy == 0`**，确立严格 `Step 0 (DRAINING,0) -> Step 1 (cache_mutex) -> Step 2 (zip_gate_mutex) -> Step 3 CAS(FINALIZING,0) -> Step 4 固定顺序销毁 (先 cache 后 zip)` 流程。
  4. **P0-02.4 部分原生销毁失败安全隔离：** 引入逐锁生命周期状态（`LIVE` / `DESTROYED` / `DESTROY_FAILED`）与遇错即停规则；任一原生 `destroy` 非零**必转 `QUARANTINED (5)`**（绝不置 `DESTROYED`、绝不回滚 `ACTIVE`、绝不重 `init`、重复 `Shutdown` 调 `destroy` **`0` 次**、宿主内存滞留至进程退出），并明文记录 POSIX `EBUSY`（QoI）与 Win32 无 `DestroySRWLock` 的不对称性。
  5. **P0-03 补齐 `zip_gate_busy: 1 -> 0` 至 `drain_seq` 触发列表 & 严禁 `end_commit` 后再读 `c->coord_ctrl`：** 保持 `unlock -> inc_seq -> end_commit` 单作用域铁律；明确双 `inc_seq` 均位于 `unlock` 后、`end_commit` 前，诚实记录 `end_commit(1->0)` 依赖有界 `wait_slice_ms(5u)` 轮询。
  6. **保留第六轮已验设计：** 方案 B（`publish_gate()` 为报告交付唯一逻辑线性化点，修正为按状态掩码判等 `ARCX_COORD_GET_STATE(...) == ARCX_COORD_ACTIVE`）、`ACTIVE | DRAINING` 清理许可、Win32 `memcpy` 位模式转换与 `_Static_assert`、`inc_seq` 统一返回新值、非实时 SLA 实测分布措辞及 macOS 差异矩阵（同时修正 Win32 `TryAcquireSRWLockExclusive` 最低版本为 **Windows 7+ / Server 2008 R2+**、`Sleep` 早醒语义、`platform_win32.c:36` 与 `platform_posix.c:65,131-143` 待修清单）。

---

## 1. 原生存储、可移植分工与私有头隔离

1. **私有头隔离：** 在严格私有的 [`src/libarcx/platform/platform.h`](src/libarcx/platform/platform.h) 中按 `#if defined(_WIN32)` 引入 `#ifndef _WIN32_WINNT` -> `#define _WIN32_WINNT 0x0601`（若外部传 `< 0x0601` 则 `#error`）、`#ifndef WIN32_LEAN_AND_MEAN` + `<windows.h>`（要求 Windows SDK `>= 10.0.20348.0` 以防 `/std:c11` `/Zc:preprocessor` 下 `C5105` `/WX` 失败；若临时受限于旧 SDK 则仅包裹 `<windows.h>` 局部 `#pragma warning(push/disable:5105/pop)`）+ `<stddef.h>`（`offsetof`）+ `<string.h>`（`memcpy`），`#else` 引入 `<pthread.h>` + `<stdatomic.h>`；`include/arcx/*.h` 永远不得包含上述头文件（`T-SYNC-12`）。
2. **直接原生存储与非原子 `initialized`：** Win32 直接存储 `SRWLOCK native;` / `CONDITION_VARIABLE native;`；POSIX 直接存储 `pthread_mutex_t native;` / `pthread_cond_t native;`。**`uint8_t initialized` 为非原子字段**：低阶原语 `init`/`destroy`/`is_initialized` 必须在外部生命周期串行化下调用。**（第七轮纠偏，撤回第六轮误述）** 在 Coordinator 中，`coord_ctrl` + `ARCX_COORD_FINALIZING (7u)`（内部 Option B1）**仅**保护“仍在 Coordinator 内持许可的线程不与原生 Mutex 销毁竞态”；**对 `free(c)`、宿主指针并发入口与 `DESTROYED -> UNINIT` 重初始化，`coord_ctrl` 无法独立保护已释放指针，必须由外部调用方提供生命周期串行化（Option A：join / 外部闸门）**。
3. **Coordinator 彻底废弃 CondVar 等待：** `cache_mutex` / `zip_gate_mutex` 仅允许在已持有 `arcx_coord_commit_permit` 期间通过 **`arcx_coord_mutex_lock_or_poison()`** 获取（禁阻塞 `mutex_lock()`，禁在未持 `commit_permit` 时获取锁）；Single-Flight / BudgetPool / ZIP Gate / Shutdown 全部采用 **无锁原子代际 `notify_seq` + 锁外单调切片休眠 `arcx_plat_wait_slice_ms()`**（**0 处调用 `arcx_plat_cond_*` / `pthread_cond_*` / `CONDITION_VARIABLE` / `SleepConditionVariableSRW`**）。通用 `arcx_plat_cond_*` 仅作低阶平台原语（`T-SYNC-04`–`09`、`T-SYNC-13G`）。
4. **标准标注：** `_Atomic` / `memory_order_seq_cst` 属 **ISO C11（ISO/IEC 9899:2011）**，而非 POSIX.1-2017（POSIX.1-2024 才对齐 C11/C17）。

---

## 2. 内部接口契约、Win32 位模式安全与错误传递

### 2.1 编译期静态断言与 Win32 无 UB 位模式转换

States `4 = ARCX_COORD_POISONED`（`UINT32_C(4) << 29 = 0x80000000u`）、`5 = ARCX_COORD_QUARANTINED`（`UINT32_C(5) << 29 = 0xA0000000u`）、**`6 = ARCX_COORD_DESTROYED`（`UINT32_C(6) << 29 = 0xC0000000u`）** 与 **`7 = ARCX_COORD_FINALIZING`（`UINT32_C(7) << 29 = 0xE0000000u`）** 均会置位 bit 31。为消除 C11 `§6.5.7p4` 有符号左移 UB、`§6.5.7p5` 负 `LONG` 右移实现定义行为、`§6.3.1.3p3` 实现定义转换及 MSVC `/W4 /WX` / Clang `-Wsign-conversion` 警告，**强制规定所有移位/掩码均在 `uint32_t` 上完成，且 Win32 `LONG <-> uint32_t` 统一通过 `memcpy` 位模式转换**：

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
/* In platform_win32.c / unit test, also assert offsetof(arcx_plat_mutex, native) % _Alignof(SRWLOCK) == 0,
 * offsetof(arcx_plat_cond, native) % _Alignof(CONDITION_VARIABLE) == 0,
 * and container _Alignof >= member _Alignof (including under MSVC ARM64 /std:c11 /volatile:iso). */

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

- **禁止裸读/裸写：** 任何路径严禁直接读/写 `a->raw`（尤其在 Win32 ARM64 下，`volatile LONG` 读**不是** `seq_cst`；MSVC x64/ARM64EC 默认 `/volatile:ms`，而 ARM64 默认 `/volatile:iso`，故 ARM64 验证须显式以 `/std:c11 /volatile:iso` 独立报告），仅允许通过下列辅助函数访问。
- **初始化前置：** 首次向其他线程发布包含 `arcx_plat_atomic_u32` 的结构前，POSIX 须经 `atomic_init(&a->raw, initial)`，Win32 经 `InterlockedExchange(&a->raw, arcx_u32_to_win32_long(initial))`。

### 2.2 原子辅助与同步原语精确原型

```c
/* Return-value contracts (ALL seq_cst on BOTH POSIX and Win32):
 *  - load_seq: NOT const on param (honest about Win32 InterlockedCompareExchange RMW; avoids -Wcast-qual / C11 6.7.3p6 UB).
 *              Note: LOCK CMPXCHG (x64) / exclusive or LSE op (ARM64) issues a cache-line RFO write-intent cycle;
 *              acceptable for cold/low-contention Coordinator.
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

/* Mutex & CondVar low-level primitives (lifecycle externally serialized; errno=0 / SetLastError(0) on OK):
 *   - init:    returns ARCX_PLAT_INIT_OK (0), _ERR_CLEAN (-1), or _ERR_LIVE_ROLLBACK_FAILED (-2)
 *   - destroy: returns 0 (clears initialized=0; errno=0 / SetLastError(0)) or -1 (errno=saved_rc [EINVAL on precheck; EIO fallback if 0]
 *              / Win32 ERROR_INVALID_PARAMETER; LEAVES obj->initialized UNCHANGED — never forces 1!)
 *   - trylock: returns ARCX_PLAT_TRYLOCK_{ACQUIRED,BUSY,ERROR}; POSIX never relies on errno set by pthread.
 *   - lock:    internal low-level / non-Coordinator tests ONLY (FORBIDDEN inside Coordinator!).
 *   - unlock:  precondition = initialized & held by caller. OK -> 0 (errno=0 / SetLastError(0));
 *              precheck fail -> -1 (errno=EINVAL / SetLastError(ERROR_INVALID_PARAMETER));
 *              POSIX pthread_mutex_unlock() != 0 -> errno=saved_rc [EIO fallback], return -1, MUST NOT retry unlock
 *              (in `cleanup:` too!), Coordinator treats mutex INDETERMINATE & calls latch_poison(c).
 *              Win32 ReleaseSRWLockExclusive() returns void (unowned/freed SRWLOCK is UB). */
int arcx_plat_mutex_init(arcx_plat_mutex *m);
int arcx_plat_mutex_destroy(arcx_plat_mutex *m);
int arcx_plat_mutex_lock(arcx_plat_mutex *m);
arcx_plat_trylock_result arcx_plat_mutex_trylock(arcx_plat_mutex *m);
int arcx_plat_mutex_unlock(arcx_plat_mutex *m);

int arcx_plat_cond_init(arcx_plat_cond *cond);
int arcx_plat_cond_destroy(arcx_plat_cond *cond);
int arcx_plat_cond_signal(arcx_plat_cond *cond);
int arcx_plat_cond_broadcast(arcx_plat_cond *cond);
arcx_plat_wait_result arcx_plat_cond_wait(arcx_plat_cond *cond, arcx_plat_mutex *m);
arcx_plat_wait_result arcx_plat_cond_timedwait_ms(arcx_plat_cond *cond, arcx_plat_mutex *m, uint32_t timeout_ms);

/* Portable TLS storage-class macro:
 *   - MSVC C (< VS 2022 17.8 lacked _Thread_local; 17.8+ pulls in vcruntime140_threads.dll):
 *     always use __declspec(thread) (works on all MSVC / clang-cl versions, Win7+ implicit TLS).
 *   - Non-MSVC C11: uses core C11 keyword _Thread_local (independent of <threads.h> / __STDC_NO_THREADS__).
 *     (If an older compiler lacks _Thread_local, replace with a pthread_key_create/getspecific accessor.) */
#if defined(_MSC_VER) && !defined(__cplusplus)
#  define ARCX_THREAD_LOCAL __declspec(thread)
#else
#  define ARCX_THREAD_LOCAL _Thread_local
#endif

/* Thread-local (TLS) secondary diagnostic slot — cleared to all-zero on entry to every
 * arcx_plat_mutex_init() / arcx_plat_cond_init(). Returned pointer is invalidated by the next
 * arcx_plat_*_init() call on the same thread or thread exit (never pass across threads!). */
typedef struct arcx_plat_sync_diag {
    int32_t primary_err;                /* Populated across ALL failure branches A / B / C / D / E */
    int32_t secondary_attr_destroy_err; /* Non-zero whenever POSIX cleanup/rollback attr_destroy failed */
    uint8_t attr_cleanup_unconfirmed;   /* 1 whenever ANY attr_destroy returned non-zero (Branches A, B, AND C) */
    uint8_t reserved[3];
} arcx_plat_sync_diag;
const arcx_plat_sync_diag *arcx_plat_sync_get_last_diag(void);

void arcx_plat_thread_yield(void); /* POSIX: sched_yield() (ignores rc); Win32: SwitchToThread() (BOOL is non-error) */
/* Monotonic sleep slice [0..60000 ms]:
 *   0       -> POSIX calls sched_yield() DIRECTLY (not void helper): 0 (errno=0), or -1 (errno=saved_errno, EIO fallback);
 *              Win32 calls SwitchToThread(), SetLastError(0), returns 0.
 *   1..60000-> POSIX clock_nanosleep (timespec = {ms/1000, (ms%1000)*1000000L}): sleeps >= requested (excl. EINTR -> 0, errno=0);
 *              normal completion sets errno=0.
 *              Win32 Sleep(slice_ms): may return SHORTER OR LONGER than slice_ms when < tick resolution;
 *              clears SetLastError(0) and returns 0. Callers MUST loop on real QPC/monotonic elapsed time!
 *   >60000  -> returns -1 (errno=EINVAL / SetLastError(ERROR_INVALID_PARAMETER)) WITHOUT sleeping
 *   OS err  -> returns -1 (errno=saved_rc on POSIX clock_nanosleep; Win32 Sleep returns void)
 * NOTE: Called UNLOCKED — never sets mutex INDETERMINATE! */
int  arcx_plat_wait_slice_ms(uint32_t slice_ms);
```

### 2.3 POSIX / Win32 原子与休眠错误传递总表（含 macOS 可移植矩阵与正确 Win32 最低版本）

| 操作 / API 类别 | POSIX / Linux / FreeBSD | macOS (`__APPLE__`, 延期 `OPEN-03`) | Windows 7+ / Server 2008 R2+ (x64); Windows 10+ (ARM64) | TLS 错误清理契约 |
|---|---|---|---|---|
| **直接返回 `rc` 类** (`pthread_*`, `clock_nanosleep`) | 返回 `0` 或正整数错误码（**绝不写 `errno`**） | 无 `clock_nanosleep` & `pthread_condattr_setclock`；须在 `__APPLE__` 下定义 `_DARWIN_C_SOURCE`（因 `platform_posix.c:1` 设 `_POSIX_C_SOURCE 200809L`）以暴露 `mach_wait_until`（返回 `kern_return_t`，**非** POSIX `rc`/`errno`，须经 `mach_timebase_info()` 安全换算）与 `pthread_cond_timedwait_relative_np`（伪唤醒重试须重算剩余相对超时并校验 `now==0 \|\| now<start`）；`nanosleep` 按 `CLOCK_REALTIME` 定义（XNU 内部单调时钟；`-1`+`errno`） | 无适用（Win32 `TryAcquireSRWLockExclusive` **最低 Windows 7 / Server 2008 R2，`_WIN32_WINNT >= 0x0601`**，返 `BOOLEAN` 从不设 `LastError`；`Sleep` 返 `void`） | 失败：清理后显式写 **`errno = saved_rc`**；成功/非错误结果（`ACQUIRED`/`BUSY`/`SIGNALED`/`TIMEOUT`/`EINTR` 早退 `0`/正常 `yield` `0`）：显式写 **`errno = 0`** / Win32 **`SetLastError(0)`** |
| **写 `errno` 类** (`clock_gettime`, macOS `nanosleep`, `sched_yield`) | 返 `-1` 并置 `errno` | 同左 | `QPF`/`QPC` 仅 `FALSE` 时保留 `GetLastError()`（非 API 失败须先 `SetLastError(0)`） | 失败即刻保存 `saved_errno = errno`；`clock_gettime` 兜底 `EIO` |
| **前置校验失败** | `NULL`/`!initialized`/`slice_ms > 60000u`/`timeout_ms > 60000u` | 同左 | 同左 | POSIX 置 `errno = EINVAL`；Win32 置 `SetLastError(ERROR_INVALID_PARAMETER)` |
| **Win32 `TryAcquireSRWLockExclusive`** | — | — | 非 `0` = `ACQUIRED`，`0` = `BUSY`（**绝不读 `GetLastError()`**） | `ARCX_PLAT_TRYLOCK_ERROR` 在 Win32 **仅**源于前置校验失败 |

*(注：已登记、严禁在本轮修改的既有源码/构建前置修补项（待获批实现时落地）：`src/libarcx/platform/platform_posix.c:52` (`atomic_load_explicit((atomic_int *)&flag->value, ...)` 丢弃 `const` 违 Clang `-Wcast-qual`)；`platform_posix.c:63` (`memory_order_release`) 及 `:65` (`#else` `__ATOMIC_RELEASE`) 须对齐为 `seq_cst`；`platform_posix.c:131-143` 须补 `clock_gettime` `EIO` 兜底与干净 `errno`；`src/libarcx/platform/platform_win32.c:36` `arcx_plat_atomic_flag_load_acquire` 存在丢弃 `const` 转换 `(volatile long *)&flag->value` 违 `-Wcast-qual`；`platform_win32.c:75-112` 非 API 失败分支未清 `SetLastError(0)` 且 `else` 分支 `rem_ns` 未钳制 `999,999,999ULL`；`cmake/ArcxCompilerWarnings.cmake` 须为 GCC/Clang 启用 `-Wcast-qual`。)*

### 2.4 `arcx_plat_wait_slice_ms` 与实际时延声明（非 SLA 统一措辞）
- **`<= 5 ms` 仅是请求休眠切片参数（requested slice），绝非 POSIX 或 Windows 的无条件实时唤醒保证！**
- **POSIX `clock_nanosleep(CLOCK_MONOTONIC, 0, &req, NULL)`** 保证**至少**休眠请求时长（排除 `EINTR`），受 timer slack、CFS 调度与 VM 抢占影响；
- **Windows `Sleep(slice_ms)`**（Microsoft Learn 官方契约）：当 `dwMilliseconds` 小于系统时钟中断分辨率（默认约 **`15.625 ms`**）时，**可能比请求时长更短（早醒）或更长**（ARM64 异构核/节能定时器合并会放大偏差）。因此所有调用方（含 `Shutdown 5000 ms`）**必须依据真实单调 `QPC`/`CLOCK_MONOTONIC` 流逝时长循环判断，绝不得按切片次数计超时**。
- **`T-SYNC-10` / `T-BM-13d` 一律严禁将 `<= 5 ms` 或 `<= 30 ms` 作为无条件 SLA 或硬性通过门槛**；必须真实记录测试环境（OS/CPU/timer 分辨率；注意 Win32 `GetSystemTimeAdjustment` 返回的是**基础**时钟增量而非 `timeBeginPeriod` 动态提升分辨率）与 **`min / p50 / p95 / max`** 实测分布。
- `clock_nanosleep` 传入 `rmtp = NULL`；信号风暴持续 `EINTR` 时外层循环仍受单调 `deadline` / `ARCX_COORD_LOCK_MAX_WAIT_MS` 有界约束。

---

## 3. POSIX / Windows 生命周期、`attr_destroy` 与不对称性

### 3.1 POSIX `pthread_*_init` 回滚与双重失败（精确对齐 IEEE Std 1003.1-2017）
1. **标准明文规定（POSIX.1-2017）：**
   - `pthread_mutexattr_destroy()` / `pthread_condattr_destroy()` 成功返 `0`，失败直接返回错误号（不设 `errno`），且不返回 `[EINTR]`；
   - 使用已成功销毁的属性对象（未重 `*_init`）或销毁未初始化/非法属性对象均为 **UB**；
   - `pthread_mutex_destroy` 对忙锁的 `[EBUSY]` 探测在 POSIX.1-2017 属可选实现质量（may fail）；**对 `pthread_cond_destroy`，Issue 7 已将 `[EBUSY]`/`[EINVAL]` 从规范 `ERRORS` 列表中移除**，真实忙条件变量销毁为 **UB**（仅 mock 钩子可安全注入 `EBUSY`），绝不能替代排空保证；
   - `PTHREAD_MUTEX_NORMAL` 未持有或重复 `unlock()` 为 **UB**（不保证 `EPERM`）；同线程 `pthread_mutex_trylock` 对已持有 `NORMAL` 锁立刻返回 `EBUSY`（不死锁）；
   - `pthread_*_init` 成功后，再销毁 `attr` 不影响已初始化的原生对象；标准**未保证** `attr_destroy` 失败时内部资源已释放或重试销毁安全。
2. **ARCX 自选防御策略（明确与标准分开，全部 5 分支 A–E 统一写 TLS `arcx_plat_sync_diag`）：**
   - **分支 A（`*_init == 0` 后 `attr_destroy` 返 `rc_ad != 0`，回滚 `pthread_*_destroy == 0`）：** 清 `obj->initialized = 0`，`errno = rc_ad`，`diag = { primary_err = rc_ad, secondary_attr_destroy_err = rc_ad, attr_cleanup_unconfirmed = 1 }`，返 `ARCX_PLAT_INIT_ERR_CLEAN (-1)`（`attr_destroy` 调用计数严格 `== 1`）。
   - **分支 B（`*_init == 0` 后 `attr_destroy` 返 `rc_ad != 0`，回滚 `pthread_*_destroy` 返 `rc_del != 0` 如 `EBUSY`）：** **保留 `obj->initialized = 1`**，`errno = rc_del`，`diag = { primary_err = rc_del, secondary_attr_destroy_err = rc_ad, attr_cleanup_unconfirmed = 1 }`，返 `ARCX_PLAT_INIT_ERR_LIVE_ROLLBACK_FAILED (-2)`。
   - **分支 C（主 `settype`/`setclock`/`*_init` 失败返 `saved_primary_rc`，清理 `attr_destroy` 亦返 `rc_ad != 0` 双重失败）：** **禁止 `(void)pthread_*attr_destroy(&attr)` 吞错**；隔离废弃栈上 `attr`，**绝不二次调用 `attr_destroy`**（严格 `1` 次），保持 `obj->initialized = 0`，`errno = saved_primary_rc`，`diag = { primary_err = saved_primary_rc, secondary_attr_destroy_err = rc_ad, attr_cleanup_unconfirmed = 1 }`，返 `-1`。
   - **分支 D（`attr_init` 本身失败返 `rc`）：** 调用 `attr_destroy` **`0` 次**，保持 `obj->initialized = 0`，`errno = rc`，`diag = { primary_err = rc, secondary_attr_destroy_err = 0, attr_cleanup_unconfirmed = 0 }`，返 `-1`。
   - **分支 E（常规单错：主 `settype`/`setclock`/`*_init` 失败返 `rc` 且清理 `attr_destroy == 0`）：** 保持 `obj->initialized = 0`，`errno = rc`，`diag = { primary_err = rc, secondary_attr_destroy_err = 0, attr_cleanup_unconfirmed = 0 }`，返 `-1`（`NULL` 前置检查返 `-1`、既有 `initialized == 1` 返 `-2`；两者均写 `primary_err = EINVAL` [Win32 `ERROR_INVALID_PARAMETER`]、`secondary = 0`、`unconfirmed = 0`，保留 `m->native` 不动）。

### 3.2 Windows `SRWLOCK` / `CONDITION_VARIABLE` 生命周期与跨平台不对称性
- **无 Win32 `Destroy*` syscall、无 `EBUSY` 探测：** `arcx_plat_mutex_destroy()` 在 Windows 上返回 `0` **仅代表前置参数校验（非 `NULL`、`initialized == 1`）通过并清除了包装标记 `initialized = 0`，绝不证明没有任何线程正持有或尝试获取该 `SRWLOCK`**！
- **严禁原始清零：** 严禁依赖内部内存布局，严禁在通用 `destroy` 中调用 `memset`/`ZeroMemory`/`RtlZeroMemory`/`SecureZeroMemory`/`RtlSecureZeroMemory`；
- 仅在外部与内部均确证全部持有者与等待者退出后清 `initialized = 0`；再次使用**必须**调用官方 `InitializeSRWLock` / `InitializeConditionVariable`。

---

## 4. `coord_ctrl` 打包状态机、Permit 所有权模型与报告发布决定

### 4.1 统一状态编码与生命周期图（提升 `7u` 为 `ARCX_COORD_FINALIZING`）

**3-bit 状态域编码 `0..7` 全部分配（不再保留未使用哨兵）：**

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
    ARCX_COORD_POISONED    = 4u, /* Terminal (0x80000000u): commits == 0 forever; NO destroy, NO re-init, NO free */
    ARCX_COORD_QUARANTINED = 5u, /* Terminal (0xA0000000u): Shutdown timeout/clock/partial-destroy err; NO destroy, NO re-init, NO free */
    ARCX_COORD_DESTROYED   = 6u, /* Internally destroyed (0xC0000000u): commits == 0; free/re-init requires Option A external join! */
    ARCX_COORD_FINALIZING  = 7u  /* Exclusive native-destroy phase (0xE0000000u): commits == 0; blocks ALL entrants & latch_poison! */
} arcx_coord_state;

#define ARCX_COORD_PACK(st, cnt) \
    ((((uint32_t)(st) & 0x7u) << ARCX_COORD_STATE_SHIFT) | ((uint32_t)(cnt) & ARCX_COORD_COMMIT_MASK))
#define ARCX_COORD_GET_STATE(v)   (((uint32_t)(v)) >> ARCX_COORD_STATE_SHIFT)
#define ARCX_COORD_GET_COMMITS(v) (((uint32_t)(v)) & ARCX_COORD_COMMIT_MASK)
```

- **终态不可恢复与存储释放规则：**
  - `POISONED (4)` 与 `QUARANTINED (5)` **均严格持续至进程退出**，禁止重新初始化、禁止调用 `pthread_*_destroy`、禁止释放 Coordinator 宿主内存；
  - **`QUARANTINED (5)` 正式语义 — 第 7.2 轮定案方案 A（立即 CAS 生效 + 已持锁临界区安全完成，严禁与方案 B 混用）：**
    - *为何选方案 A 而非方案 B（延迟等待隔离标志）：* 3-bit 状态域 `0..7` 已全部分配；方案 B 若等全部 Permit 归零则无法满足 `5000 ms` 总时限且在 `Q14` 线程卡死/崩溃时永久挂死（最终仍须退回方案 A），双字 `q_req + coord_ctrl` 还引入额外 `POISONING` 竞态。
    - *方案 A 严格契约：* `try_quarantine()` 原子 `CAS((DRAINING, c) -> (QUARANTINED, c))` 立即生效；**此后严禁一切新的 `begin_commit()`（含 `ACTIVE` 与 `CLEANUP`）、严禁一切新的原生锁获取（`lock_or_poison()` 必返 `ERR_QUARANTINED`，若 `trylock` 并发刚获锁则零写入立即 `unlock`）与一切新工作**；已取得 Permit 但尚未持锁者直接退出归还 `end_commit()`；**已经持有原生 Mutex 并进入临界区的线程允许完成该有界临界区并严格按 `unlock -> 必要的 inc_seq（仅当本临界区确实改动了受护状态且 became_zero 在锁内采样）-> end_commit()` 收尾**（不得凭空中止半更新临界区，也不得在 `end_commit()` 后再访问任何 Coordinator 字段）；`QUARANTINED` 终态持续至进程退出，**严禁 `destroy`、`reset`、`free(c)` 或被任何状态覆写**；`latch_poison()` 在 `QUARANTINED` 下返 `ERR_ALREADY_STATE`（无操作）。
    - *`QUARANTINED` 下已登记 ZIP Waiter 的终态计数保留（7.2.1 明确）：* 若 Waiter 已在锁内登记 `zip_gate_waiters` 并释放 Mutex 与 Permit 在锁外休眠，醒后尝试 `begin_commit(0, &p)` 失败（`ERR_QUARANTINED`）时**必须直接返回 `ARCX_ERR_INTERNAL`（新 Permit 获取 `0` 次、新锁获取 `0` 次、严禁伪造 `end_commit()`、严禁无锁修改受保护字段、严禁 destroy/reset/free）**；此时 **`zip_gate_waiters`（及同理未能持锁清理的 `in_flight` / `budget`）允许在 `QUARANTINED` 终态保留非零值**，该对象不再满足正常 Shutdown 排空条件**绝不构成解除隔离的理由**，宿主内存持续保留至进程退出。
  - `FINALIZING (7)` 仅由唯一获胜的 `Shutdown` 调用方通过 `CAS((DRAINING, 0) -> (FINALIZING, 0))` 进入：**拒绝一切新 `begin_commit()`（包括 `allow_draining = 1`），拒绝 `latch_poison()` 与并发 `try_quarantine()` 覆写**，使原生 `destroy()` 与所有内部入口严格互斥；
  - `DESTROYED (6)` 仅在 `FINALIZING` 下**全部**原生 OS `destroy()` 返回 `0` 后经 `CAS((FINALIZING, 0) -> (DESTROYED, 0))` 置位；**`DESTROYED (6)` 仅证明内部任务排空完成，不阻止未同步的外部裸指针调用者读取 `c->coord_ctrl`**——因此 `free(c)` 与 `DESTROYED -> UNINIT` 显式重置**必须**在外部生命周期串行化（Option A：全部 API 调用者已退出/join）下执行！
  - **为什么 `QUARANTINED`/`POISONED` 后旧 `report` 依然安全可读？** 每个已交付 `arcx_capability_report` 深拷贝入私有不可变内存池，与 Coordinator 零指针共享。

```mermaid
stateDiagram-v2
    [*] --> UNINIT: "(0, 0)"
    UNINIT --> ACTIVE: "init_activate CAS (0,0)->(1,0)"
    ACTIVE --> ACTIVE: "begin/end commit (c <-> c+/-1, c < MAX)"
    ACTIVE --> DRAINING: "begin_drain CAS (1,c)->(2,c)"
    ACTIVE --> POISONED: "latch_poison CAS (1,0)->(4,0)"
    ACTIVE --> POISONING: "latch_poison CAS (1,c>0)->(3,c)"
    DRAINING --> FINALIZING: "5-field predicate==0 -> begin_finalize CAS (2,0)->(7,0)"
    DRAINING --> POISONED: "latch_poison CAS (2,0)->(4,0)"
    DRAINING --> POISONING: "latch_poison CAS (2,c>0)->(3,c)"
    DRAINING --> QUARANTINED: "Shutdown timeout/clock/outer-sleep err -> try_quarantine CAS (2,c)->(5,c)"
    FINALIZING --> DESTROYED: "ALL native destroy()==0 -> finish_finalize(c,1) CAS (7,0)->(6,0)"
    FINALIZING --> QUARANTINED: "ANY native destroy()!=0 -> finish_finalize(c,0) CAS (7,0)->(5,0)"
    POISONING --> POISONED: "last end_commit CAS (3,1)->(4,0)"
    POISONED --> POISONED: "Terminal until process exit (NO destroy, NO re-init, NO free)"
    QUARANTINED --> QUARANTINED: "Terminal until process exit (NO destroy, NO re-init, NO free)"
    DESTROYED --> DESTROYED: "Reset R2/R4 clean init failure/rollback (stay DESTROYED; retryable)"
    DESTROYED --> QUARANTINED: "Reset R3/R5/R6 live-rollback/rollback-destroy fail (terminal)"
    DESTROYED --> UNINIT: "Reset R1 (Option A join, BOTH mutex init==0 ONLY)"
```

### 4.2 P0-01 正式技术决定：Commit Permit 所有权模型对比与 **方案 A 定案**

**撤回第六轮夸大表述：** C11 没有 move-only 类型或借用检查器。普通结构体 `{ owner, active, kind, reserved }` 在 C11 语言层面**无法阻止同线程 `p2 = p1;` 复制后双重归还，也无法阻止跨线程并发读写非原子 `&p`（C11 `§5.1.2.4p25` UB）**。

#### 方案对比矩阵（P0-01.2）

| 审查项目 | **方案 A（选定）：严格线程私有栈上 Permit** | 方案 B1（仅 TID，无登记表） | 方案 B2（无锁固定大小原子槽位表 + `thread_uid` + 单调代际） |
|---|---|---|---|
| **线程归属** | 调用契约保证（可选 `#if !defined(NDEBUG)` 存 `tid` 调试断言） | 运行时检测 TID（有线程退出后 TID 复用盲区） | 单调 `uint64_t thread_uid` + 槽位代际强验证 |
| **重复归还** | 单一变量顺序双还必返 `ERR_INVALID_PERMIT` | 同左 | `CAS(slot, token -> 0)` 强拒绝 |
| **复制令牌 (`p2 = p1`)** | **C11 语言层不能阻止**（依赖审查/单 `cleanup:`/可选 Debug 槽位） | **仍失败！**（副本有相同 `tid` 与 `active==1`） | **可阻止**（第二个副本 `CAS(slot, token->0)` 失败） |
| **并发访问安全** | 仅在线程私有前置条件下安全 | 同方案 A（非原子 `&p` 仍 UB） | 共享原子槽位表无竞争 |
| **数据竞争风险** | 跨线程共享 `&p` 为 UB（严禁在测试中无同步共享 `&p`） | 同方案 A | 低（需 64 位原子与槽位扫描/伪共享处理） |
| **跨平台实现** | **POSIX / Win32 MSVC / Win32 Clang / ARM64 完全一致** | 差（`pthread_t` 不透明 vs Win32 `DWORD`） | 需新增 §2.2 尚无的 `64-bit` CAS 辅助（`InterlockedCompareExchange64`） |
| **额外内存** | **0 堆分配**（16 B 栈变量） | 0 堆分配 | 固定表 ~1–4 KiB；且 `ACTIVE_COMMITS_MAX` 被迫缩至槽位上限 `N` |
| **实现复杂度** | **最低**；无新锁、无新失败路径、保持 `ACTIVE_COMMITS_MAX = 0x1FFFFFFFu` | 低但给虚假安全感 | 高：两字更新（须先 `CAS slot->0` 再减 `coord_ctrl`）+ 槽位耗尽错误 |

**正式技术决策：** Release 生产代码**正式采纳方案 A（严格线程私有栈上 Permit）**。不引入新全局锁或动态分配；若未来安全等级强制要求 Release 运行时防御内部 `p2 = p1` 复制错误，应切换至方案 B2（**绝不**选 B1 或带锁注册表）。

#### Permit 结构、强制契约与 Coordinator 全量原子函数原型

```c
typedef enum arcx_coord_permit_kind {
    ARCX_COORD_PERMIT_NONE    = 0u,
    ARCX_COORD_PERMIT_ACTIVE  = 1u, /* allow_draining == 0: may write Rows 1-7 & inc_seq Rows 10-12 */
    ARCX_COORD_PERMIT_CLEANUP = 2u  /* allow_draining == 1: ONLY cleanup own Rows 4-7 & inc_seq Rows 10-12 */
} arcx_coord_permit_kind;

/* Thread-private, stack-scoped permit (Option A — NOT language-enforced move-only in C11!).
 * RULES: MUST be initialized with ARCX_COORD_COMMIT_PERMIT_INIT; NEVER copied (p2 = p1);
 *        NEVER passed by value or across threads; NEVER escaped; single `cleanup:` label.
 * Debug owner ID uses a naturally aligned uint64_t cached in ARCX_THREAD_LOCAL from a process-global _Alignas(8) _Atomic uint64_t counter (Win32: InterlockedIncrement64)
 * (NO 4-byte reserved[0..3] cast at offset 10, NO POSIX pthread_t truncation, NO Win32 DWORD reuse!). */
typedef struct arcx_coord_commit_permit {
    struct arcx_backend_coordinator *owner;
    uint8_t active;      /* 1 ONLY while held after successful begin_commit; cleared once by end_commit */
    uint8_t kind;        /* arcx_coord_permit_kind (enforces ACTIVE vs CLEANUP write scope) */
    uint8_t reserved[6]; /* Pure reserved padding, zeroed (never cast to uint32_t*!) */
#if !defined(NDEBUG)
    uint64_t debug_thread_uid; /* 8-byte aligned; cached once in ARCX_THREAD_LOCAL from process-global _Alignas(8) _Atomic uint64_t / Win32 InterlockedIncrement64 (>=1) */
#endif
} arcx_coord_commit_permit;

#if !defined(NDEBUG)
#  define ARCX_COORD_COMMIT_PERMIT_INIT { NULL, 0u, 0u, { 0u }, 0u }
#else
#  define ARCX_COORD_COMMIT_PERMIT_INIT { NULL, 0u, 0u, { 0u } }
#endif

#define ARCX_COORD_LOCK_MAX_WAIT_MS 5000u

typedef enum arcx_mutex_life {
    ARCX_MUTEX_LIFE_LIVE           = 0u,
    ARCX_MUTEX_LIFE_DESTROYED      = 1u,
    ARCX_MUTEX_LIFE_DESTROY_FAILED = 2u
} arcx_mutex_life;

typedef enum arcx_coord_quarantine_reason {
    ARCX_COORD_QREASON_NONE                   = 0u,
    ARCX_COORD_QREASON_SHUTDOWN_TIMEOUT       = 1u,
    ARCX_COORD_QREASON_CLOCK_ERROR            = 2u,
    ARCX_COORD_QREASON_SHUTDOWN_SLEEP_ERROR   = 3u,
    ARCX_COORD_QREASON_PARTIAL_DESTROY_FAILED = 4u,
    ARCX_COORD_QREASON_RESET_REINIT_FAILED    = 5u
} arcx_coord_quarantine_reason;

typedef struct arcx_coord_destroy_diag {
    int32_t rc;                 /* Wrapper return: 0 (OK) or -1 (failed) */
    arcx_os_error_domain domain;/* Saved OS error domain (POSIX_ERRNO / WIN32_ERROR / NONE) */
    int64_t os_code;            /* Saved positive errno / GetLastError() (0 on OK; POSIX EIO / Win32 ERROR_INVALID_PARAMETER fallback) */
} arcx_coord_destroy_diag;

typedef enum arcx_coord_mutex_role {
    ARCX_COORD_MUTEX_NONE  = 0u,
    ARCX_COORD_MUTEX_CACHE = 1u,
    ARCX_COORD_MUTEX_ZIP   = 2u
} arcx_coord_mutex_role;

typedef struct arcx_coord_reset_err_slot {
    arcx_coord_mutex_role mutex_role;
    int32_t rc;                  /* Wrapper rc (0 / -1 / -2) */
    arcx_os_error_domain domain; /* Saved domain */
    int64_t os_code;             /* Saved errno / Win32 DWORD */
    uint8_t attr_cleanup_unconfirmed; /* 1 if POSIX attr_destroy failed during init */
    uint8_t reserved[7];
} arcx_coord_reset_err_slot;

/* Persistent Coordinator Reset diagnostics (SEPARATE from Shutdown rc_*_destroy; zero overwrite between init & rollback!) */
typedef struct arcx_coord_reset_diag {
    arcx_coord_reset_err_slot primary_init_error;     /* Failed mutex init primary error (never overwritten by rollback!) */
    arcx_coord_reset_err_slot secondary_init_error;   /* POSIX attr_destroy secondary error (if any) */
    arcx_coord_reset_err_slot rollback_destroy_error; /* Rollback cache_mutex destroy error (R5/R6 only) */
} arcx_coord_reset_diag;

typedef enum arcx_coord_ctrl_rc {
    ARCX_COORD_CTRL_OK                  =  0,
    ARCX_COORD_CTRL_ERR_DRAINING        = -1,
    ARCX_COORD_CTRL_ERR_POISONED        = -2, /* Covers POISONING and POISONED */
    ARCX_COORD_CTRL_ERR_QUARANTINED     = -3,
    ARCX_COORD_CTRL_ERR_NOT_ACTIVE      = -4, /* UNINIT, DESTROYED, or FINALIZING (for begin_commit/init_activate/begin_drain) */
    ARCX_COORD_CTRL_ERR_COMMIT_OVERFLOW = -5, /* commits == ACTIVE_COMMITS_MAX (0x1FFFFFFF) */
    ARCX_COORD_CTRL_ERR_INVALID_PERMIT  = -6, /* NULL / inactive / active!=0 on begin / wrong owner / kind */
    ARCX_COORD_CTRL_ERR_UNDERFLOW       = -7, /* commits == 0 or invalid state in end_commit -> calls latch_poison()! */
    ARCX_COORD_CTRL_ERR_ALREADY_STATE       = -8, /* Idempotent no-op for poison/try_quarantine when already POISONING/POISONED/QUARANTINED/FINALIZING */
    ARCX_COORD_CTRL_ERR_INVALID_ARG         = -9, /* c == NULL across ALL arcx_coord_* functions */
    ARCX_COORD_CTRL_ERR_RESET_INIT_FAILED   = -10,/* Reset R2/R4 clean failure/rollback: stayed DESTROYED (retryable!) */
    ARCX_COORD_CTRL_ERR_RESET_QUARANTINED   = -11 /* Reset R3/R5/R6 live/rollback failure: transitioned to QUARANTINED (terminal!) */
} arcx_coord_ctrl_rc;

/* 9 coord_ctrl operations (8 mutating CAS + 1 read-only load_seq publish_gate): */
arcx_coord_ctrl_rc arcx_coord_init_activate(struct arcx_backend_coordinator *c);    /* Requires cache & zip {initialized==1, life==LIVE}; CAS (UNINIT,0)->(ACTIVE,0); else ERR_NOT_ACTIVE */
arcx_coord_ctrl_rc arcx_coord_begin_commit(                                          /* Check order: c==NULL(INVALID_ARG, no clobber), out_permit==NULL(INVALID_PERMIT), */
    struct arcx_backend_coordinator *c, int allow_draining,                          /* out_permit->active!=0(INVALID_PERMIT, no clobber!), state, cnt==MAX. Clean reject zeroes *out_permit. */
    arcx_coord_commit_permit *out_permit);
arcx_coord_ctrl_rc arcx_coord_end_commit(                                            /* Checks c!=NULL, permit!=NULL, active==1, owner==c, kind in {ACTIVE,CLEANUP} (owner!=c MUST NOT clear active!). */
    struct arcx_backend_coordinator *c, arcx_coord_commit_permit *permit,            /* Clears permit strictly AFTER checks. Nullable out_post_state receives LOCAL next_st (unchanged on ERR_UNDERFLOW); */
    arcx_coord_state *out_post_state);                                               /* FORBIDDEN to re-read c->coord_ctrl post-CAS! */
arcx_coord_ctrl_rc arcx_coord_latch_poison(struct arcx_backend_coordinator *c);      /* CAS (ACTIVE|DRAINING,c)->(c?POISONING:POISONED,c); POISONING/POISONED/QUARANTINED/FINALIZING->ERR_ALREADY_STATE; UNINIT/DESTROYED->ERR_NOT_ACTIVE */
arcx_coord_ctrl_rc arcx_coord_publish_gate(struct arcx_backend_coordinator *c);      /* Wait-free: ARCX_COORD_GET_STATE(load_seq(&c->coord_ctrl))==ACTIVE -> OK; else mapped ERR_DRAINING/POISONED/QUARANTINED/NOT_ACTIVE */
arcx_coord_ctrl_rc arcx_coord_begin_drain(struct arcx_backend_coordinator *c);       /* CAS (ACTIVE,c)->(DRAINING,c); DRAINING->ERR_DRAINING, POISONING/POISONED->ERR_POISONED, QUARANTINED->ERR_QUARANTINED, FINALIZING/DESTROYED/UNINIT->ERR_NOT_ACTIVE */
arcx_coord_ctrl_rc arcx_coord_try_quarantine(struct arcx_backend_coordinator *c);    /* CAS (DRAINING,c)->(QUARANTINED,c), NEVER blind store; POISONING/POISONED/QUARANTINED/FINALIZING->ERR_ALREADY_STATE; ACTIVE/UNINIT/DESTROYED->ERR_NOT_ACTIVE */
arcx_coord_ctrl_rc arcx_coord_begin_finalize(struct arcx_backend_coordinator *c);    /* CAS (DRAINING,0)->(FINALIZING,0); sole winner owns native mutex destroy() */
arcx_coord_ctrl_rc arcx_coord_finish_finalize(                                       /* CAS (FINALIZING,0)->(all_ok?DESTROYED:QUARANTINED,0). On CAS failure: fail-closed (NEVER return OK, */
    struct arcx_backend_coordinator *c, int all_native_destroyed_ok);                /* NEVER blind-store DESTROYED, NEVER retry destroy, NEVER free(c)!). Write destroy diags STRICTLY BEFORE CAS. */

/* Coordinator Poison-Aware Lock Acquisition (MUST be called ONLY while holding an active commit_permit!): */
typedef enum arcx_coord_lock_rc {
    ARCX_COORD_LOCK_OK               =  0, /* Exclusively acquired; caller owns unlock */
    ARCX_COORD_LOCK_ERR_INVALID_ARG  = -1, /* NULL / active!=1 / kind not in {ACTIVE,CLEANUP} / permit.owner!=c / max_wait_ms>60000 */
    ARCX_COORD_LOCK_ERR_POISONED     = -2, /* POISONING / POISONED (0 unlock needed) */
    ARCX_COORD_LOCK_ERR_QUARANTINED  = -3, /* QUARANTINED */
    ARCX_COORD_LOCK_ERR_NOT_ACTIVE   = -4, /* UNINIT / DESTROYED / FINALIZING / (DRAINING when held_permit->kind != ARCX_COORD_PERMIT_CLEANUP) */
    ARCX_COORD_LOCK_ERR_BUSY_TIMEOUT = -5, /* Healthy BUSY hit max_wait_ms (0 means single trylock attempt only) */
    ARCX_COORD_LOCK_ERR_CANCELLED    = -6, /* opt_ctx cancelled during backoff */
    ARCX_COORD_LOCK_ERR_DEADLINE     = -7, /* opt_ctx max_elapsed_ms exceeded during backoff */
    ARCX_COORD_LOCK_ERR_TRYLOCK_FAIL = -8, /* Precheck or POSIX non-EBUSY trylock error (triggers latch_poison) */
    ARCX_COORD_LOCK_ERR_SLEEP_FAIL   = -9, /* wait_slice_ms returned -1 (worker lock_or_poison -> latch_poison(); Shutdown outer loop -> try_quarantine()) */
    ARCX_COORD_LOCK_ERR_CLOCK_FAIL   = -10 /* monotonic_now_ns()==0 or now<start (worker -> latch_poison(); Shutdown -> try_quarantine()) */
} arcx_coord_lock_rc;

/* Checks coord_ctrl + opt_ctx checkpoint on ALL 4 initial yield iterations AND every 1 ms sleep slice,
 * AND re-checks coord_ctrl immediately AFTER trylock == ACQUIRED (unlocking immediately with 0 writes whenever
 * !(state == ACTIVE || (state == DRAINING && held_permit->kind == ARCX_COORD_PERMIT_CLEANUP)), returning mapped
 * ERR_POISONED / ERR_QUARANTINED / ERR_NOT_ACTIVE!).
 * If an ACTIVE-permit caller receives ERR_NOT_ACTIVE (due to DRAINING mid-backoff), it MUST drop the ACTIVE permit
 * and re-acquire a CLEANUP permit to clean up own Rows 4-7! Note: on Win32, TRYLOCK_FAIL/SLEEP_FAIL occur ONLY on
 * precheck failure (valid slice_ms <= 60000 never fails natively). */
arcx_coord_lock_rc arcx_coord_mutex_lock_or_poison(
    struct arcx_backend_coordinator *c,
    arcx_plat_mutex *m,
    const arcx_coord_commit_permit *held_permit,
    arcx_context *opt_ctx,
    uint32_t max_wait_ms);

/* Option A external-join-only transactional Reset (NO 4th RESETTING state bit needed — exclusive single-threaded post-join!).
 * Strict execution order (NEVER clear reset_diag or mutate any field before ALL 4 preconditions pass!):
 *   1. Check c != NULL -> else return ARCX_COORD_CTRL_ERR_INVALID_ARG (-9) (zero writes).
 *   2. Check exact load_seq(&c->coord_ctrl) == (DESTROYED, 0) -> else return per-state code with ZERO writes/ZERO diag clear:
 *        UNINIT / ACTIVE / DRAINING / FINALIZING / (DESTROYED && commits!=0) -> ERR_NOT_ACTIVE (-4)
 *        POISONING / POISONED                                               -> ERR_POISONED (-2)
 *        QUARANTINED                                                        -> ERR_QUARANTINED (-3)
 *   3. Check cache_mutex.initialized == 0 -> else return ERR_NOT_ACTIVE (-4) (invariant mismatch; ZERO writes/ZERO diag clear!).
 *   4. Check zip_gate_mutex.initialized == 0 -> else return ERR_NOT_ACTIVE (-4) (invariant mismatch; ZERO writes/ZERO diag clear!).
 *   5. ONLY AFTER steps 1-4 ALL pass, clear this round's reset_diag (do NOT clear prior Shutdown rc_*_destroy until R1 commits).
 *   6. Begin transactional init of cache_mutex, then zip_gate_mutex (set each lock's life = LIVE ONLY AFTER its init() returns 0).
 *   7. ONLY AFTER BOTH mutexes succeed (R1), zero seqs/counters/qreason/rc_*_destroy/reset_diag and store coord_ctrl = (UNINIT, 0).
 *   - R1 (cache=0, zip=0): both {1, LIVE}, zero seqs/counters/qreason/rc_*_destroy/reset_diag -> coord_ctrl=(UNINIT,0), OK.
 *   - R2 (cache=-1 clean): no zip init, no extra destroy, snapshot TLS diag -> both {0, DESTROYED}, keep (DESTROYED,0), ERR_RESET_INIT_FAILED (-10).
 *   - R3 (cache=-2 live rollback fail): no zip init/retry/re-init/free -> cache {1, DESTROY_FAILED}, zip {0, DESTROYED}, qreason=RESET_REINIT_FAILED, (QUARANTINED,0), ERR_RESET_QUARANTINED (-11).
 *   - R4 (cache=0, zip=-1 clean, rollback cache=0): snapshot zip TLS diag BEFORE rollback -> both {0, DESTROYED}, keep (DESTROYED,0), ERR_RESET_INIT_FAILED (-10).
 *   - R5 (cache=0, zip=-1 clean, rollback cache=-1): snapshot zip TLS diag BEFORE rollback, store rollback_destroy_error WITHOUT overwriting primary/secondary -> cache {1, DESTROY_FAILED}, zip {0, DESTROYED}, qreason=RESET_REINIT_FAILED, (QUARANTINED,0), ERR_RESET_QUARANTINED (-11).
 *   - R6 (cache=0, zip=-2 live rollback fail): snapshot zip TLS diag ({1, DESTROY_FAILED}); single rollback attempt on cache_mutex (Policy 1, unshared under Option A): if 0 -> cache {0, DESTROYED}, if -1 -> cache {1, DESTROY_FAILED} & record rollback_destroy_error WITHOUT overwriting zip errors -> qreason=RESET_REINIT_FAILED, (QUARANTINED,0), ERR_RESET_QUARANTINED (-11).
 *   - R3/R5/R6 transition: write quarantine_reason = RESET_REINIT_FAILED strictly before updating coord_ctrl (DESTROYED,0)->(QUARANTINED,0) via cas_seq (or seq_cst store/InterlockedExchange under Option A) — do NOT call try_quarantine()! Capture rollback_destroy_error.{domain, os_code} directly from errno [EIO fallback] / GetLastError() [ERROR_INVALID_PARAMETER fallback] after destroy() returns -1 (never read stale TLS init diag).
 * Win32 note: InitializeSRWLock is void/infallible and DestroySRWLock does not exist; in Reset (where Steps 3-4 already verified initialized==0), R2-R6 are triggered via internal mock fault hooks! */
arcx_coord_ctrl_rc arcx_coord_reset_after_external_join(struct arcx_backend_coordinator *c);
```

*(注：`DESTROYED -> UNINIT` 复位不设并发 CAS 函数，**严格限定在 Option A 外部全部线程已 join 后**，通过内部 `arcx_coord_reset_after_external_join()` 经 `atomic_init` / `InterlockedExchange` 与重新初始化原生锁完成。)*

#### `begin_commit()` / `end_commit()` 全 12 条路径 *Exactly-Once* 证明（P0-01.3）

| # | 路径 | 交错与状态转移 | 结果与 *Exactly-Once* 保证 |
|---:|---|---|---|
| 1 | **`begin` 正常成功** | `load (ACTIVE, c)` -> `CAS (ACTIVE, c) -> (ACTIVE, c+1)`；设 `permit={c, 1, ACTIVE}`（`allow_draining=1` 设 `CLEANUP`）。并发 `begin_drain` 时 CAS 失败重读：拒绝新工或重试 `CLEANUP`。 | `OK`，计数 `+1`，`active=1` |
| 2 | **`begin` 遇 `DRAINING`** | `allow_draining==0` -> 返 `ERR_DRAINING`、`permit={0}`；`allow_draining==1` -> `CAS (DRAINING, c) -> (DRAINING, c+1)`。 | 拒则 `0`；准入清理则 `+1` |
| 3 | **`begin` 遇 `POISONING`** | 无论 `allow_draining` 为 `0` 或 `1`，均返 `ERR_POISONED`、`permit={0}`。 | `0` 计数变动 |
| 4 | **`begin` 遇 `POISONED`** | 终态 `0x80000000u`，返 `ERR_POISONED`、`permit={0}`。 | `0` 计数变动 |
| 5 | **`begin` 计数达上限** | 在 `cnt+1u` **前**检验 `cnt == 0x1FFFFFFFu`，防进位污染状态位（如 `ACTIVE(1)` -> `DRAINING(2)`）。 | `ERR_COMMIT_OVERFLOW`，`permit={0}` |
| 6 | **`end` 正常归还** | 验 `c!=NULL && permit!=NULL && active==1 && owner==c` -> 置 `permit={0}` -> `CAS (st, cnt) -> (next_st, cnt-1)`；`*out_post_state = next_st`（禁重读 `c->coord_ctrl`）。 | `OK`，精确 `-1` |
| 7 | **`end` 重复调用** | 第 1 次清 `active=0` 并 `-1`；第 2 次见 `active==0` 返 `ERR_INVALID_PERMIT`，不碰 `coord_ctrl`。*(注：方案 A 下 `p2=p1` 复制或跨线程 `&p` 由审查/Debug TID/TSan 禁绝，见上表)* | 第 2 次 `0` 变动 |
| 8 | **`end` 错误 Coordinator** | `c1` 的许可传入 `end_commit(c2, &p)`：`owner != c2` 失败，**严禁清零 `p.active`**！ | `c2` `0` 变动；`c1` 许可完整保留 |
| 9 | **`end` 计数为零 / 非法态** | `cnt==0u` 或态为 `UNINIT`/`POISONED`/`DESTROYED`/`FINALIZING`（检验在 `cnt-1u` 前，防绕至 `0x1FFFFFFFu`）-> 返 `ERR_UNDERFLOW` 并触发 **`latch_poison()`**。 | `0` 下溢；异常态 fail-closed |
| 10 | **CAS 竞争重试** | `permit.active` 在进入 `end_commit` 循环前已单次置 `0`；强 `cas_seq` 失败时必回填最新 `*expected`，重查状态后仅重试减 `1`。 | 精确单次 `-1` |
| 11 | **多 Permit 并发归还** | `(POISONING, 2)` 下 ThA (`pA`) 与 ThB (`pB`) 并发归还：`cas_seq` 全序线性化，胜者 `(3,2)->(3,1)`，败者重读并晋升 `(3,1)->(4,0)`。 | 总减 `2`，**精确 1 线程**观察 `POISONED` |
| 12 | **持许可线程异常退出 / 漏还** | ThA 取得 `(ACTIVE, 1)` 后经 `pthread_exit`/`ExitThread`/`longjmp`/崩溃未调 `end_commit`：**12a)** Shutdown 入 `DRAINING (2,1)` 等满 `5000 ms` -> `try_quarantine` `(5,1)`，**`0` 销毁**、滞留宿主内存、返 `ARCX_ERR_BUSY`；**12b)** 若并发 `latch_poison` -> `(POISONING, 1)` 永久停驻，Shutdown 见 `POISONING` **绝不调 `try_quarantine`、绝不销毁**、返 `ARCX_ERR_INTERNAL`。 | Fail-closed；`0` UAF / `0` 错误销毁 |

- **12 条退出路径统一 `cleanup:` 铁律：** 每个持许可作用域**只允许单一 `cleanup:` 出口标签**，覆盖：1) 正常完成、2) L4 探针失败、3) OOM、4) Cancel、5) Deadline、6) POSIX Sleep 错、7) POSIX 非 `EBUSY` Trylock 错、8) Win32 Trylock 参数错、9) 单调时钟错 / `INDETERMINATE`、10) Poisoning、11) Shutdown、12) 非法入参（另：路径 12 之外的“线程异常退出/漏还”按上表 12a/12b 物理兜底为 `QUARANTINED` 或滞留 `POISONING`）。

### 4.3 P0-01 报告发布决定：**方案 B（`publish_gate()` 为唯一逻辑线性化点）**
- 入口首行在 **`if (out_report != NULL)`** 保护下置 `*out_report = NULL`；
- 私有不可变 `built_report` 与 Coordinator 零指针共享；
- **`arcx_coord_publish_gate(c)`** 执行 **`ARCX_COORD_GET_STATE(arcx_plat_atomic_u32_load_seq(&c->coord_ctrl)) == ARCX_COORD_ACTIVE`**（**修正第六轮误写“raw `== 1u`”**！若 `active_commits > 0`，`coord_ctrl` 原始值并非 `1u`）：
  - 见 `state != ACTIVE`：释放 `built_report`，保持 `*out_report == NULL`，返 `ARCX_STATUS_ERROR`；
  - 见 `state == ACTIVE`：逻辑线性化于 `T_poison_req` 之前，安全赋值 `*out_report = built_report` 并返 `OK`（物理零触碰共享 Coordinator 内存）。

### 4.4 共享与状态字段写入保护审计矩阵（14 项 + 3 项生命周期补充）

| # | 字段 | 保护对象 | 允许读路径 | 允许写路径 | `POISONING` 后可写？ | `QUARANTINED` 后可写？ | 需 `begin/end_commit`？ | 清理/销毁规则 |
|---:|---|---|---|---|---|---|---|---|
| 1 | `runtime_fingerprint` | `cache_mutex` | `ACTIVE` 持锁 | L2 漂移刷新 | 否（仅已持锁者完成当前临界区） | 否（仅已持锁者完成当前临界区，禁新获取） | **是（`ACTIVE`）** | 禁在终态新开操作；随宿主滞留 |
| 2 | `probe_epoch` | `cache_mutex` | `ACTIVE` 持锁 | `FORCE_REPROBE` 过检后 | 同上 | 同上 | **是（`ACTIVE`）** | 不可回滚；随宿主滞留 |
| 3 | Capability cache | `cache_mutex` | `ACTIVE` 持锁 | insert/invalidate/evict | 同上 | 同上 | **是（`ACTIVE`）** | 禁在终态回收 |
| 4 | `in_flight` slots | `cache_mutex` | `ACTIVE\|DRAINING` | 建(`ACTIVE`)/删己(`CLEANUP`) | 否（仅已持锁者完成当前临界区） | 否（仅已持锁者完成当前临界区，禁新锁） | **是（按 `kind`）** | 终态滞留零 UAF |
| 5 | `active_probe_budget_bytes` | `cache_mutex` | `ACTIVE\|DRAINING` | 预留(`ACTIVE`)/归还(`CLEANUP`) | 同上 | 同上 | **是（按 `kind`）** | Shutdown 独立检 `== 0` |
| 6 | `zip_gate_busy` | `zip_gate_mutex` | `ACTIVE\|DRAINING` | 取(`ACTIVE`)/释(`CLEANUP`) | 同上 | 同上 | **是（按 `kind`）** | Shutdown 独立检 `== 0` |
| 7 | `zip_gate_waiters` | `zip_gate_mutex` | `ACTIVE\|DRAINING` | `++`(`ACTIVE`)/`--`(`ACTIVE` on `pred==true` / `CLEANUP` on `cleanup_waiter`) | 同上 | 同上 | **是（按 `kind`）** | 终态滞留零 UAF |
| 8 | `shutting_down` | **已废弃删除** | — | — | — | — | — | 由 `coord_ctrl` `DRAINING` 取代（0 引用） |
| 9 | `coord_ctrl` | 无锁原子 | 全路径 `load_seq` | 仅限 **8 个** `seq_cst` CAS 函数（第 9 个 `publish_gate` 只读） | 仅 `end_commit` 晋升 `POISONED` | 仅 `end_commit` 减至 `0`（保 `QUARANTINED`） | 自身即准入载体 | 仅 `Option A` 外部 join 后可释放 |
| 10 | `sf_budget_seq` | 无锁原子 | **持许可** `load_seq` | **仅限 `unlock` 后、`end_commit` 前** `inc_seq` | 仅已改状态之已持锁临界区收尾 | **仅已改状态之已持锁临界区收尾（`Q4–Q7/Q9b/Q10b`）** | **是（受保于 `commits>0`）** | 防 `DESTROYED` UAF |
| 11 | `zip_gate_seq` | 无锁原子 | **持许可** `load_seq` | 同上（含 `zip_gate_busy: 1->0`） | 同上 | 同上（`Q11a`） | **是（受保于 `commits>0`）** | 防 `DESTROYED` UAF |
| 12 | `drain_seq` | 无锁原子 | **持许可** `load_seq` | 同上：**`in_flight` / `budget` / `zip_gate_waiters` 归 0 时，及 `zip_gate_busy: 1->0` 且 `waiters == 0` 时必增** | 同上 | 同上（`became_zero` 在锁内采样） | **是（受保于 `commits>0`）** | 与 §5.1 严格一致 |
| 13 | `built_report` | 线程独占 | 构造线程 | 构造线程 | 是（线程私有） | 是（释放） | 否 | 独占释放，0 UAF |
| 14 | `*out_report` | 调用方独占 | 调用方 | `if (out_report) *out_report = NULL` 及 `publish_gate()==ACTIVE` 后 | 仅当 `T_publish < T_poison_req` | 同左 | 否 | 零引用 Coordinator |
| 15 | `cache_mutex.initialized` / `life` | 非原子（`life` 属 Coordinator） | **持许可** / `FINALIZING` | `init` / 唯一获胜 `Shutdown` 在 `FINALIZING` 下 | 否 | 否（只读诊断） | **是（B1）/ `FINALIZING`** | `LIVE=0, DESTROYED=1, DESTROY_FAILED=2` |
| 16 | `zip_gate_mutex.initialized` / `life` | 非原子（`life` 属 Coordinator） | **持许可** / `FINALIZING` | 同上 | 否 | 否（只读诊断） | **是（B1）/ `FINALIZING`** | 同上 |
| 17 | `arcx_plat_sync_diag` | **TLS（`ARCX_THREAD_LOCAL`）** | 本线程只读 | `arcx_plat_*_init` 入口清零并写入 | 是（线程私有） | 是 | 否（无共享状态） | 下次同线程 `init` 覆写 |
| 18 | `quarantine_reason` | 原子 write-once (`arcx_plat_atomic_u32`) | `load_seq`（**仅观察 `state == QUARANTINED` 后有效！**） | `CAS(NONE -> reason)` 于 `try_quarantine` 前（若并发 `latch_poison` 胜出，该值按契约被忽略）或 `finish_finalize(c,0)` 前 / Reset R3/R5/R6 | 否（忽略） | 否（不可覆写） | 否（`seq_cst`） | 无竞争、无阻塞 |
| 19 | `rc_cache_destroy` | `arcx_coord_destroy_diag` | 仅 `load_seq == QUARANTINED` 后 | **仅唯一获胜 `Shutdown` 在 `finish_finalize(c,0)` `seq_cst` CAS 前写** | 否 | 否（只读） | 否（`FINALIZING` 独占） | 存 `{rc, domain, os_code}` |
| 20 | `rc_zip_destroy` | `arcx_coord_destroy_diag` | 同上 | 同上 | 否 | 否（只读） | 否（`FINALIZING` 独占） | 存 `{rc, domain, os_code}` |
| 21 | `reset_diag.primary_init_error` | `arcx_coord_reset_err_slot` | Option A 单线程 / `QUARANTINED` 后只读 | 仅 `reset_after_external_join()`（绝不被回滚覆盖！） | 否 | 否（只读） | 否（Option A 独占） | 含 `mutex_role` + `attr_cleanup_unconfirmed` |
| 22 | `reset_diag.secondary_init_error` | `arcx_coord_reset_err_slot` | 同上 | 同上（POSIX `attr_destroy` 副错） | 否 | 否（只读） | 否（Option A 独占） | 不覆盖主错 |
| 23 | `reset_diag.rollback_destroy_error` | `arcx_coord_reset_err_slot` | 同上 | 同上（仅 R5/R6 回滚 `cache_mutex` 销毁失败写） | 否 | 否（只读） | 否（Option A 独占） | 不覆盖主/副 init 错 |

### 4.5 POSIX C11 与 Win32 原子操作精确对照

| 逻辑操作 | POSIX C11（`ISO/IEC 9899:2011 §7.17.3`） | Windows 7+ (x64) / Win 10+ (ARM64) | 同步关系与说明 |
|---|---|---|---|
| **`load_seq(a)`** | `atomic_load_explicit(&a->raw, memory_order_seq_cst)` | `arcx_win32_long_to_u32(InterlockedCompareExchange(&a->raw, 0, 0))` | 全屏障进入全局全序 `S`；非 `const` 参数防 `-Wcast-qual` |
| **`cas_seq(a, &exp, des)`** | `atomic_compare_exchange_strong_explicit(&a->raw, exp, des, seq_cst, seq_cst)` | `LONG p = InterlockedCompareExchange(&a->raw, u2l(des), u2l(*exp));` 失败必写 **`*exp = l2u(p);`** | 强 CAS，全屏障参与 `S` |
| **`inc_seq(a)`** | `atomic_fetch_add_explicit(&a->raw, 1u, memory_order_seq_cst) + 1u` | `arcx_win32_long_to_u32(InterlockedIncrement(&a->raw))` | **双端统一返回自增后的新值**（mod $2^{32}$） |
| **普通 Mutex** | `pthread_mutex_trylock` / `pthread_mutex_unlock` | `TryAcquireSRWLockExclusive` / `ReleaseSRWLockExclusive` | acquire/release `synchronizes-with`（`unlock_P -sw-> lock_W`） |

---

## 5. `notify_seq` 无锁等待、5 字段 Shutdown Quiescence 谓词与部分销毁失败

### 5.1 单作用域铁律：**`unlock(mutex) -> inc_seq(&chan_seq) [-> inc_seq(&drain_seq)] -> end_commit(&permit)`**
- **`became_zero` 必须在持锁期内采样为局部变量**（严禁锁外重读共享计数器）；
- 若同时触发域通道（`sf_budget_seq` 或 `zip_gate_seq`）与 `drain_seq`，**两次 `inc_seq()` 均必须严格位于 `unlock()` 之后、`end_commit()` 之前**（`active_commits >= 1` 期间）；
- **完整触发清单：** `probe_epoch++` (`sf_budget_seq`)、`in_flight` 删槽 (`sf_budget_seq` + 归 0 时 `drain_seq`)、`active_probe_budget_bytes` 归还 (`sf_budget_seq` + 归 0 时 `drain_seq`)、**`zip_gate_busy: 1 -> 0` (`zip_gate_seq` + `waiters == 0` 时 `drain_seq`)**、`zip_gate_waiters--` (归 0 时 `drain_seq`)；
- **`end_commit()` 最后一条访存即 `cas_seq`：** 成功后只允许从局部变量 `next_st` 写 `*out_post_state`，**严禁再读 `c->coord_ctrl` 或任何 Coordinator 字段**；
- **诚实延迟说明：** `end_commit(1 -> 0)` 无法在 `end_commit` 之后再调 `inc_seq(&drain_seq)`，故 Shutdown 在等待 `active_commits: 1 -> 0` 期间依赖有界 `wait_slice_ms(5u)` 轮询（仅影响退出延迟，不影响正确性）。

### 5.2 七类交错无永久丢失唤醒证明与 **F-02 正常关闭/取消/超时 Waiter `CLEANUP` 排空协议（Round 7.3 定案：方案 A）**

**Round 7.3 `F-02` 设计选择（方案 A 优于方案 B）：**
- **方案 A（选定 — 复用 `CLEANUP` Permit 与线程私有 `registered` 标志）：** 保留 **3-bit 状态编码 `0..7`** 与单锁一致性（`zip_gate_busy` 与 `zip_gate_waiters` 同受 `zip_gate_mutex` 保护）。Waiter 在锁内登记 `zip_gate_waiters++` 时置线程私有局部变量 **`registered = 1`**（仅本线程可见，绝不共享）。当遇到 `cancel`、`deadline`、`ERR_DRAINING` 或 `lock_or_poison` 返回 `ERR_CANCELLED`/`ERR_DEADLINE`/`ERR_NOT_ACTIVE` 时，**统一进入 `cleanup_waiter:`**：先释放所持 `ACTIVE` 许可（若有），再获取 **`CLEANUP` 许可（`allow_draining = 1`）** 并以 **`opt_ctx = NULL`、有界上限 `ARCX_COORD_LOCK_MAX_WAIT_MS (5000 ms)`** 获取 `zip_gate_mutex`，锁内执行 `assert(zip_gate_waiters > 0); zip_gate_waiters--; became_zero = (zip_gate_waiters == 0); registered = 0;`，随后严守 **`unlock -> if (became_zero) inc_seq(&drain_seq) -> end_commit`**。仅当 `begin_commit(c, 1, &p)` 或 `lock_or_poison` 因 `QUARANTINED`/`POISONING`/`POISONED`/`FINALIZING`（或致命 OS 错）失败时，才返 `ARCX_ERR_INTERNAL` 并按 7.2.1 终态保留 `zip_gate_waiters`（**绝不无锁减计数、绝不伪造 `end_commit()`**）。
- **为何不选方案 B（将 `zip_gate_waiters` 改为锁外独立 `_Atomic uint32_t`）：** 1) 拆散 `zip_gate_busy` 与 `zip_gate_waiters` 的单锁原子性，`zip_gate_busy: 1->0` 判定 `waiters == 0` 触发 `drain_seq` 会引入双字竞态与漏通知；2) 仍须 `CLEANUP` 许可防 `FINALIZING`/`free(c)` 竞态；3) 新增原子递减证明与状态耦合成本更高。

**Waiter 完整安全协议（含 `registered` exactly-once 与 `cleanup_waiter:`）：**
```text
int registered = 0;
int became_zero = 0;
arcx_coord_commit_permit p = ARCX_COORD_COMMIT_PERMIT_INIT;
arcx_result_status exit_rc = ARCX_STATUS_OK;

if (begin_commit(c, 0, &p) != OK) return mapped_err; /* 0 许可，禁调 end_commit */
if (lock_or_poison(c, &c->zip_gate_mutex, &p, opt_ctx, rem_ms) != OK) {
    end_commit(c, &p, NULL); return mapped_err;
}
while (!pred) {
    if (!registered) { c->zip_gate_waiters++; registered = 1; } /* 登记与 pred 检查同持锁！(8.3 须防 UINT32_MAX 溢出) */
    seen = load_seq(&c->zip_gate_seq);
    if (arcx_plat_mutex_unlock(&c->zip_gate_mutex) != 0) {
        latch_poison(c); end_commit(c, &p, NULL); return ARCX_ERR_INTERNAL; /* 禁重试 unlock */
    }
    end_commit(c, &p, NULL);
    for (;;) {
        if (check_cancel_or_deadline(opt_ctx, &exit_rc) != OK) {
            if (exit_rc == ARCX_ERR_INTERNAL) { latch_poison(c); return ARCX_ERR_INTERNAL; } /* 时钟故障直接 fail-closed 毒化 */
            goto cleanup_waiter; /* cancel/deadline -> CLEANUP (cancel 优先于 deadline, T-CTX-10) */
        }
        if (wait_slice_ms(<= 5 ms) != 0) { latch_poison(c); return ARCX_ERR_INTERNAL; } /* 0 锁、0 许可 */
        rc = begin_commit(c, 0, &p);
        if (rc == ARCX_COORD_CTRL_ERR_DRAINING) { exit_rc = ARCX_ERR_INTERNAL; goto cleanup_waiter; }
        if (rc != OK) return ARCX_ERR_INTERNAL; /* POISONING/POISONED/QUARANTINED/FINALIZING: 0 许可、终态保留 */
        changed = (load_seq(&c->zip_gate_seq) != seen);
        if (changed) break;       /* 持 ACTIVE 许可进入下方 lock_or_poison */
        end_commit(c, &p, NULL);
    }
    lrc = lock_or_poison(c, &c->zip_gate_mutex, &p, opt_ctx, rem_ms);
    if (lrc != OK) {
        end_commit(c, &p, NULL);
        if (lrc == ERR_CANCELLED || lrc == ERR_DEADLINE || lrc == ERR_NOT_ACTIVE || lrc == ERR_BUSY_TIMEOUT) {
            exit_rc = (lrc == ERR_NOT_ACTIVE) ? ARCX_ERR_INTERNAL : map_lock_rc(lrc);
            goto cleanup_waiter; /* 8.3-P1-1: 健康锁超时同样须经 CLEANUP 减计数，防误进 QUARANTINED */
        }
        return ARCX_ERR_INTERNAL; /* POISONED/QUARANTINED/TRYLOCK_FAIL/SLEEP_FAIL/CLOCK_FAIL: 终态保留 */
    }
}
/* 正常获锁且 pred == true: 同一不中断临界区内完成注销与占用 (期间禁提前 return)！ */
if (registered) { c->zip_gate_waiters--; registered = 0; }
/* ... 执行 zip_gate_busy = 1，随后检查 unlock() != 0 -> latch_poison，再 end_commit ... */
return ARCX_STATUS_OK;

cleanup_waiter: /* 此时绝不持锁、绝不持 ACTIVE 许可 (registered == 1) */
if (begin_commit(c, 1, &p) != OK) return ARCX_ERR_INTERNAL; /* QUARANTINED/POISONING/POISONED/FINALIZING: 终态保留 */
if (lock_or_poison(c, &c->zip_gate_mutex, &p, NULL, ARCX_COORD_LOCK_MAX_WAIT_MS) != OK) {
    /* 注意 opt_ctx = NULL：已取消/超时的 Context 仍须在 5000ms 有界内完成 CLEANUP 减计数！
     * 若在 ACTIVE 态下罕见命中 BUSY_TIMEOUT，fail-closed 保留 zip_gate_waiters 至 Shutdown 隔离。 */
    end_commit(c, &p, NULL);
    return ARCX_ERR_INTERNAL; /* 终态保留，绝不绕锁修改 */
}
became_zero = 0;
if (registered) {
    /* assert(c->zip_gate_waiters > 0); */
    c->zip_gate_waiters--;
    became_zero = (c->zip_gate_waiters == 0);
    registered = 0; /* exactly-once: 本线程绝不会二次递减 */
}
if (arcx_plat_mutex_unlock(&c->zip_gate_mutex) != 0) {
    latch_poison(c); end_commit(c, &p, NULL); return ARCX_ERR_INTERNAL; /* 禁重试 unlock、禁 inc_seq */
}
if (became_zero) inc_seq(&c->drain_seq);
end_commit(c, &p, NULL);
return exit_rc; /* 正常 CLEANUP 完成后保留原 CANCELLED / RESOURCE_LIMIT / BUSY_TIMEOUT / DRAINING(INTERNAL) 语义 */
```

- **A–G 七类交错证明完全保持不变**（`unlock_P -sw-> lock_W`、`seen -hb-> inc_seq`、无边沿丢信、刷新 `seen` 防多生产者漏醒、致命错无锁退出）。由于 `load_seq(&zip_gate_seq)` 与 `lock_or_poison(m)` 均在 `commit_permit` 内，且 `wait_slice_ms` 前已释放 `permit`，**既不会阻碍 `POISONING -> POISONED` 推进，也不会与 `FINALIZING` 销毁发生 UAF 竞态**；同时 `F-02` **`cleanup_waiter:`** 保证正常 `DRAINING`/`cancel`/`deadline` 下 `zip_gate_waiters` 干净归 `0` 并触发 `drain_seq`，使正常 `Shutdown` 稳定收束至 `DESTROYED (6)` 而非轻易进入 `QUARANTINED`！
- **场景 1（已登记 `zip_gate_waiters++`，尚未进入休眠即触发 `cancel`/`deadline`/`DRAINING`）：** 因 `registered = 1` 在首次 `unlock` 前即置位，`cleanup_waiter:` 路径完全覆盖休眠前退出，保证计数 *exactly-once* 递减。
- **场景 6–9（`CLEANUP` 许可被拒 / 多 Waiter 并发退出 / `QUARANTINED` 并发）：** 若 `begin_commit(1, &p)` 被拒（仅限 `POISONING`/`POISONED`/`QUARANTINED`/`FINALIZING`/`DESTROYED`/`UNINIT`），直接返 `ARCX_ERR_INTERNAL` 且终态保留 `zip_gate_waiters`；多 Waiter 退出经 `zip_gate_mutex` 串行化，各自私有 `registered` 精确 `1->0` 一次，最后一个归零者采样 `became_zero == 1` 后在 `unlock` 与 `end_commit` 之间递增 `drain_seq`；`QUARANTINED` 立即生效时已持锁清理者按 7.2 方案 A 安全完成当前临界区并收尾。
- **场景 10（`5000 ms` 有界排空与 `opt_ctx = NULL` 备注）：** `cleanup_waiter:` 中 `lock_or_poison` 传 `opt_ctx = NULL` 与 `max_wait_ms = ARCX_COORD_LOCK_MAX_WAIT_MS (5000 ms)`，避免已取消 Context 自阻清理；若 Shutdown 与 Waiter 同时处于 `DRAINING`，Waiter 持短临界区减 `zip_gate_waiters` 即刻释放，绝无无限等待，Shutdown 在既定 `5000 ms` 总限内可完成排空。 *(注：对于 `Single-Flight` / `BudgetPool` 无计数器等待者同理，醒后 `DRAINING` 直接退出无需 `CLEANUP` 减计数；仅持有登记计数的 `zip_gate_waiters` 走 `cleanup_waiter:`。)*

### 5.3 32-bit `notify_seq` 回绕与 ABA 分析
- 三域物理隔离；仅用 **`!=`** 比较（禁 `<` / `>`）；POSIX 无符号回绕良定义、Win32 `memcpy` 无符号解释；极端 `5 ms` 切片回绕需 `~8.59 × 10^{11} inc/s`，且即使发生 VM 暂停触发 ABA，Option B 最多多睡 1 个切片即自愈退出（`T-SYNC-13I`）。

### 5.4 P0-02.1 完整 5 字段 Shutdown Quiescence 谓词、销毁顺序与 P0-02.4 部分销毁失败

#### 5.4.1 Trylock 入口竞争解决方案（Option B1 + `FINALIZING` + Option A）
- **问题实证（第六轮缺陷）：** 第六轮允许 `lock_or_poison` 在未持 `commit_permit` 时读取 `coord_ctrl == ACTIVE` 并暂停在 `trylock` 前；并发 Shutdown 将 `cache_mutex` 销毁并置 `DESTROYED`，恢复线程触发非原子 `initialized` 竞争 + `trylock(destroyed)` UB/UAF；且无 `FINALIZING` 时 `latch_poison` 可在 `destroy()` 进行中将 `DRAINING` 篡改为 `POISONED`。
- **分层混合方案：**
  1. **内部（Option B1 + `ARCX_COORD_FINALIZING = 7u`）：** 所有 Coordinator 路径访问 `cache_mutex`、`zip_gate_mutex`、`initialized` 与 `notify_seq` 必先持 `commit_permit`，销毁必先赢取 `CAS((DRAINING, 0) -> (FINALIZING, 0))` -> 数学消除一切内部 `trylock(destroyed)`、`initialized` 竞争与 `POISONED` 反转；
  2. **外部（Option A）：** 调用方在 `free(c)` 或 `DESTROYED -> UNINIT` 前**必须保证所有并发 API 调用者已退出/join**。

#### 5.4.2 唯一合法 Shutdown 顺序（5 字段独立检查，严禁字段推导）

`in_flight == 0` **不能**推导 `active_probe_budget_bytes == 0`（会计错位/部分失败可泄漏预算）；`zip_gate_waiters == 0` **不能**推导 `zip_gate_busy == 0`（唯一活跃持锁者 `waiters == 0, busy == 1` 会导致 UAF！）。必须独立检查全部 5 个字段，**且严格遵守先见 `(DRAINING, 0)` 的检查顺序**：

1. **入口与单调时钟：** 调 `begin_drain(c)`；映射全 8 态：
   - `ERR_DRAINING`（并发重复 Shutdown）-> 严禁执行 `try_quarantine` 或 `destroy`，返 `ARCX_ERR_BUSY`；
   - `ERR_NOT_ACTIVE` -> 调 `load_seq(&c->coord_ctrl)` 区分：`FINALIZING` 返 `ARCX_ERR_BUSY`（`0` `try_quarantine`、`0` `destroy`）；`DESTROYED` 幂等无操作返 `ARCX_STATUS_OK`（`0` `destroy`）；`UNINIT` 返 `ARCX_ERR_INVALID_ARGUMENT`（`0` `destroy`）；
   - `ERR_QUARANTINED` -> **幂等返回粘滞错**（读原子 `quarantine_reason`：若为 `PARTIAL_DESTROY_FAILED` 且对应失败的 `rc_cache_destroy`/`rc_zip_destroy` 满足 POSIX `EBUSY` 返 `ARCX_ERR_BUSY` [终态不可重试！]；若为 `SHUTDOWN_TIMEOUT` 返 `ARCX_ERR_BUSY`；其余含 `RESET_REINIT_FAILED` / `CLOCK_ERROR` / `SHUTDOWN_SLEEP_ERROR` / Win32 销毁预检错返 `ARCX_ERR_INTERNAL`）且调 `destroy()` **`0` 次**；
   - `ERR_POISONED`（`POISONING`/`POISONED`）-> **立即停止、不调 `try_quarantine()`、`0` 次 `destroy`、返 `ARCX_ERR_INTERNAL`**。
   *(通用辅助规则：每当 `Shutdown` 调 `try_quarantine(c)` 返回 `ERR_ALREADY_STATE` 时，必须重读 `load_seq(&c->coord_ctrl)`——若为 `POISONING`/`POISONED` 返 `ARCX_ERR_INTERNAL`，若为 `QUARANTINED` 按上方粘滞规则返回！)*
   唯一获胜者读取 `start_ns = monotonic_now_ns()`；若 `start_ns == 0` 或后续 `now == 0 || now < start_ns` -> `CAS(quarantine_reason, NONE->CLOCK_ERROR)` 后调 `try_quarantine()`，返 `ARCX_ERR_INTERNAL`（`0` `destroy`）。
2. **Step 0 — 观察 `(DRAINING, 0)`（单调化前置门）：** 循环比对真实流逝时长 `elapsed_ms >= 5000`（超时则 `CAS(quarantine_reason, NONE->SHUTDOWN_TIMEOUT)` 并调 `try_quarantine()`；获胜返 `ARCX_ERR_BUSY`，若 `ERR_ALREADY_STATE` 重读按上方规则映射）。一旦见 `coord_ctrl == (DRAINING, 0)`，计算 **`remaining_ms = 5000u - elapsed_ms`**（若 `>= 5000` 按超时处理）：
3. **Step 1 — `cache_mutex` 独立检查（持 `CLEANUP` 许可，单一 `cleanup:` 保证 `if (p.active) end_commit(c, &p, NULL);`）：** 调 `begin_commit(c, 1, &p)`（失败则回 Step 0 分支，`POISONING`/`POISONED` 直返 `INTERNAL`）；`lock_or_poison(cache_mutex, ..., remaining_ms)`（失败一律先走 `end_commit`！映射：`POISONED`/`TRYLOCK_FAIL`/`INVALID_ARG` -> `INTERNAL` 零 `try_quarantine`；`BUSY_TIMEOUT`/`CLOCK_FAIL`/`SLEEP_FAIL` -> `CAS(quarantine_reason)` + `try_quarantine()`；`ACQUIRED` 则独立验证 **`in_flight == 0 && active_probe_budget_bytes == 0`**，解锁，`end_commit`）。若非 0，锁外休眠 `wait_slice_ms(5u)`（遇 OS 错则 `SHUTDOWN_SLEEP_ERROR` + `try_quarantine()`）后回 Step 0。
4. **Step 2 — `zip_gate_mutex` 独立检查（持 `CLEANUP` 许可，同 Step 1 单一 `cleanup:` 与 `SLEEP_ERROR` 契约）：** 先重算 `elapsed_ms >= 5000` 与 `remaining_ms`，重复 Step 1 逻辑验证 **`zip_gate_busy == 0 && zip_gate_waiters == 0`**，解锁，`end_commit`。若非 0，锁外休眠 `wait_slice_ms(5u)`（遇 OS 错则 `SHUTDOWN_SLEEP_ERROR` + `try_quarantine()`）后回 Step 0。
5. **Step 3 — 独占销毁切换：** **`arcx_coord_begin_finalize(c)`：`CAS((DRAINING, 0) -> (FINALIZING, 0))`**。若失败：若仍 `DRAINING` 则回 Step 0；若 `POISONING`/`POISONED` 则**不调 `try_quarantine()`** 立即停手、`0` 销毁、返 `ARCX_ERR_INTERNAL`；若 `QUARANTINED` 则直接停手。
6. **Step 4 — 固定顺序原生销毁（遇错即停）：** 仅唯一进入 `FINALIZING (7)` 者执行：**先 `cache_mutex`，后 `zip_gate_mutex`**。
   - **全部返回 `0`：** `cache_mutex.life = DESTROYED (initialized = 0)`、`zip_gate_mutex.life = DESTROYED (initialized = 0)` -> `finish_finalize(c, 1)`（若 CAS 意外失败则 fail-closed 返 `INTERNAL`，禁盲写 `DESTROYED` 或 `free(c)`）-> **`DESTROYED (6)`**，返 `ARCX_STATUS_OK`。*(仅外部 join 后允许 `free(c)` 或 `reset_after_external_join`)*
   - **任一返回非 `0`（P0-02.4 部分销毁失败）：** 立即停止销毁后续锁！在 **`finish_finalize(c, 0)` `seq_cst` CAS 之前**记录 `rc_cache_destroy` / `rc_zip_destroy`（`{rc, domain, os_code}`）、原子 `quarantine_reason = PARTIAL_DESTROY_FAILED` 与逐锁状态（`DESTROYED` 者 `initialized = 0` 永不再碰；`DESTROY_FAILED` 者 **`initialized` 保持调用前原值不变**，绝不强行置 `1`；未尝试者 `LIVE` 保持原值）-> `finish_finalize(c, 0)` -> **`QUARANTINED (5)`**，**绝不重 `init` 已销毁锁、绝不再次调用 `destroy`、绝不释放宿主内存**；错误码映射：`domain == ARCX_OS_ERR_DOMAIN_POSIX_ERRNO && os_code == EBUSY -> ARCX_ERR_BUSY`（终态不可重试！），其余（含全部 Win32 销毁预检错 `ERROR_INVALID_PARAMETER`）`-> ARCX_ERR_INTERNAL`。

---

## 6. 最终同步原语关系总表

| 对象 | 保护内容 / 职责 | 许可与获取 | 严禁操作 |
|---|---|---|---|
| **`cache_mutex`** | `runtime_fingerprint`、`probe_epoch`、cache、`in_flight`、`active_probe_budget_bytes` | `commit_permit` + `lock_or_poison`（新写 `ACTIVE`，清理 `CLEANUP`） | 禁未持许可访问、禁阻塞 `lock`、禁持锁 L4/睡眠、禁嵌套 `zip_gate_mutex` |
| **`zip_gate_mutex`** | `zip_gate_busy`、`zip_gate_waiters` | `commit_permit` + `lock_or_poison`（取/增 `ACTIVE`，释/减 `CLEANUP`） | 禁未持许可访问、禁阻塞 `lock`、禁持锁 ZIP L4/睡眠、禁嵌套 `cache_mutex` |
| **`coord_ctrl`** | `[state:3 \| active_commits:29]` (`0..7` 全定义，含 `FINALIZING=7`) | **9 个函数**（**8 个** `seq_cst` CAS 变迁 + **1 个**只读 `publish_gate`） | 禁裸访问 `raw`、禁 `state`/`commits` 溢出/下溢、禁双还许可、禁覆写 `FINALIZING`/`POISONED` |
| **`sf_budget_seq` / `zip_gate_seq` / `drain_seq`** | 三个物理隔离的无锁通知代际 | `commit_permit` 内 `load_seq`；`unlock` 后且 `end_commit` 前 `inc_seq` | 禁共用计数器、禁 `<`/`>` 比较、禁漏 `zip_gate_busy:1->0` 触发 `drain_seq` |
| **`arcx_context.cancel_flag`** | 跨线程取消原子位 | `set_release` / `load_acquire` / `clear_seq(seq_cst)` | 无任何 OS 锁 |

---

> **v1.1 权威实现头文件差异说明（`V1E-M-07`）：** Coordinator 实际实施契约以 [`src/libarcx/coord/coord_internal.h`](src/libarcx/coord/coord_internal.h) **v1.1** 为准（见 [`P1_03_02_COORD_V1_CHANGE_PROPOSAL.md`](P1_03_02_COORD_V1_CHANGE_PROPOSAL.md)）。相对本文档历史原型摘录的增量差异：`arcx_coord_mutex_lock_or_poison()` 新增 `uint64_t ctx_start_ns` 参数且 `opt_ctx` 为 `const`、新增 `ARCX_COORD_LOCK_ERR_CTX_START_MISSING (-11)` 分离 `CTX-C1` 与真实时钟故障、新增 `get_ctrl_snapshot` / `latch_quarantine_reason` / `get_quarantine_reason` / `permit_validate` / `reset_commit_uninit`（含 `cas_seq` 清零 `quarantine_reason`）/ `reset_commit_quarantine` / `budget_try_reserve` 原型，以及将 `arcx_coord_zip_gate_release()` 的 `== 0` 保护收紧为 `!= 1u` 与 `-DNDEBUG` 运行时 `zip_gate_waiters == 0` 保护。
