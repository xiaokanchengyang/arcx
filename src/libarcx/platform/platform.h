#ifndef ARCX_PLATFORM_INTERNAL_H
#define ARCX_PLATFORM_INTERNAL_H

/*
 * Internal Platform Primitives (NEVER include in include/arcx/).
 * Isolates POSIX (<stdatomic.h>/<pthread.h>/clock_gettime/clock_nanosleep) and
 * Windows (Interlocked/SRWLOCK/CONDITION_VARIABLE/QPC/Sleep) differences from
 * higher C11 core layers.
 */

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "arcx/types.h"

#if defined(_WIN32)
#  ifndef _WIN32_WINNT
#    define _WIN32_WINNT 0x0601
#  elif _WIN32_WINNT < 0x0601
#    error "ARCX requires _WIN32_WINNT >= 0x0601 (Windows 7 / Server 2008 R2)"
#  endif
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  if defined(_MSC_VER) && !defined(__clang__)
#    pragma warning(push)
#    pragma warning(disable : 5105)
#  endif
#  include <windows.h>
#  if defined(_MSC_VER) && !defined(__clang__)
#    pragma warning(pop)
#  endif
#else
#  include <pthread.h>
#  if !defined(__STDC_NO_ATOMICS__)
#    include <stdatomic.h>
#  endif
#endif

/* Portable TLS storage-class macro (avoid vcruntime140_threads.dll on MSVC). */
#if defined(_MSC_VER) && !defined(__cplusplus)
#  define ARCX_THREAD_LOCAL __declspec(thread)
#else
#  define ARCX_THREAD_LOCAL _Thread_local
#endif

typedef struct arcx_plat_atomic_flag {
#if defined(_WIN32)
    volatile LONG value;
#elif !defined(__STDC_NO_ATOMICS__)
    atomic_int value;
#else
    volatile int value;
#endif
} arcx_plat_atomic_flag;

void arcx_plat_atomic_flag_init(arcx_plat_atomic_flag *flag, int32_t initial);
void arcx_plat_atomic_flag_set_release(arcx_plat_atomic_flag *flag);
int32_t arcx_plat_atomic_flag_load_acquire(const arcx_plat_atomic_flag *flag);
void arcx_plat_atomic_flag_clear_seq(arcx_plat_atomic_flag *flag);

/*
 * 32-bit sequentially-consistent atomic primitive (Round 7.3 / Platform Sync 8.1).
 * NEVER read or write `a->raw` directly; use only the helper functions below.
 */
#if defined(_WIN32)
typedef struct arcx_plat_atomic_u32 {
    volatile LONG raw;
} arcx_plat_atomic_u32;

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
    LONG out;
    memcpy(&out, &v, sizeof(out));
    return out;
}

static inline uint32_t arcx_win32_long_to_u32(LONG v) {
    uint32_t out;
    memcpy(&out, &v, sizeof(out));
    return out;
}
#else
#  if !defined(__STDC_NO_ATOMICS__)
typedef struct arcx_plat_atomic_u32 {
    _Atomic uint32_t raw;
} arcx_plat_atomic_u32;
#  else
typedef struct arcx_plat_atomic_u32 {
    volatile uint32_t raw;
} arcx_plat_atomic_u32;
#  endif
_Static_assert(sizeof(uint32_t) == 4 && _Alignof(arcx_plat_atomic_u32) >= 4,
               "POSIX atomic u32 must be 4-byte aligned");
#endif

/* Initialize before publishing containing struct to other threads. */
void arcx_plat_atomic_u32_init(arcx_plat_atomic_u32 *a, uint32_t initial);
/* seq_cst load (non-const param: honest about Win32 InterlockedCompareExchange RMW). */
uint32_t arcx_plat_atomic_u32_load_seq(arcx_plat_atomic_u32 *a);
/* Strong seq_cst CAS: returns 1 on success, 0 on failure (writes actual prev to *expected). */
int arcx_plat_atomic_u32_cas_seq(arcx_plat_atomic_u32 *a, uint32_t *expected, uint32_t desired);
/* seq_cst fetch-add(1) returning the NEW (incremented, mod 2^32) value on all platforms. */
uint32_t arcx_plat_atomic_u32_inc_seq(arcx_plat_atomic_u32 *a);

/*
 * Process-unique non-zero 64-bit thread UID cached once in ARCX_THREAD_LOCAL
 * (POSIX: _Alignas(8) _Atomic uint64_t; Win32: _Alignas(8) InterlockedIncrement64).
 */
uint64_t arcx_plat_current_thread_uid(void);

/*
 * Synchronization primitive types (native storage directly embedded;
 * `initialized` is non-atomic and requires external lifecycle serialization).
 */
typedef struct arcx_plat_mutex {
#if defined(_WIN32)
    SRWLOCK native;
#else
    pthread_mutex_t native;
#endif
    uint8_t initialized;
    uint8_t reserved[7];
} arcx_plat_mutex;

typedef struct arcx_plat_cond {
#if defined(_WIN32)
    CONDITION_VARIABLE native;
#else
    pthread_cond_t native;
#endif
    uint8_t initialized;
    uint8_t reserved[7];
} arcx_plat_cond;

#if defined(_WIN32)
_Static_assert(offsetof(arcx_plat_mutex, native) % _Alignof(SRWLOCK) == 0,
               "arcx_plat_mutex.native misaligned for SRWLOCK");
_Static_assert(_Alignof(arcx_plat_mutex) >= _Alignof(SRWLOCK),
               "arcx_plat_mutex alignment < SRWLOCK");
_Static_assert(offsetof(arcx_plat_cond, native) % _Alignof(CONDITION_VARIABLE) == 0,
               "arcx_plat_cond.native misaligned for CONDITION_VARIABLE");
_Static_assert(_Alignof(arcx_plat_cond) >= _Alignof(CONDITION_VARIABLE),
               "arcx_plat_cond alignment < CONDITION_VARIABLE");
#endif

/* Init return postconditions (aligned with P1_03_02_PLATFORM_SYNC_DESIGN.md §2.2). */
#define ARCX_PLAT_INIT_OK                        0
#define ARCX_PLAT_INIT_ERR_CLEAN                (-1)
#define ARCX_PLAT_INIT_ERR_LIVE_ROLLBACK_FAILED (-2)

#define ARCX_PLAT_WAIT_MAX_MS UINT32_C(60000)

typedef enum arcx_plat_trylock_result {
    ARCX_PLAT_TRYLOCK_ACQUIRED =  0,
    ARCX_PLAT_TRYLOCK_BUSY     =  1,
    ARCX_PLAT_TRYLOCK_ERROR    = -1
} arcx_plat_trylock_result;

typedef enum arcx_plat_wait_result {
    ARCX_PLAT_WAIT_SIGNALED       =  0,
    ARCX_PLAT_WAIT_TIMEOUT        =  1,
    ARCX_PLAT_WAIT_ERROR_PRECHECK = -1,
    ARCX_PLAT_WAIT_ERROR_NATIVE   = -2
} arcx_plat_wait_result;

/* TLS secondary diagnostic slot (cleared on entry to every arcx_plat_*_init()). */
typedef struct arcx_plat_sync_diag {
    int32_t primary_err;
    int32_t secondary_attr_destroy_err;
    uint8_t attr_cleanup_unconfirmed;
    uint8_t reserved[3];
} arcx_plat_sync_diag;

const arcx_plat_sync_diag *arcx_plat_sync_get_last_diag(void);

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
arcx_plat_wait_result arcx_plat_cond_timedwait_ms(
    arcx_plat_cond *cond,
    arcx_plat_mutex *m,
    uint32_t timeout_ms
);

void arcx_plat_thread_yield(void);
int arcx_plat_wait_slice_ms(uint32_t slice_ms);

/*
 * Thread-safe retryable one-time initialization primitive:
 * - Returns 0 if already ready or if `init_fn()` succeeds.
 * - Returns -1 if `init_fn()` fails (later callers retry cleanly).
 */
typedef int (*arcx_plat_init_fn)(void);
int arcx_plat_global_init_once(arcx_plat_init_fn init_fn);

typedef uint64_t (*arcx_plat_monotonic_fn)(void);
uint64_t arcx_plat_monotonic_now_ns(void);
/* Internal unit-test hook only (never exported in public headers or ABI maps). */
void arcx_plat_set_monotonic_hook_for_test(arcx_plat_monotonic_fn fn);
void arcx_plat_capture_os_error(arcx_os_error_domain *out_domain, int64_t *out_code);

/* CSPRNG bytes for internal hash seed generation (returns 0 on full read, -1 on failure) */
typedef int (*arcx_plat_random_fn)(void *buf, size_t len);
int arcx_plat_random_bytes(void *buf, size_t len);
void arcx_plat_set_random_hook_for_test(arcx_plat_random_fn fn);

/*
 * Internal deterministic fault-injection hooks (strictly ARCX_INTERNAL_TESTS only;
 * NEVER compiled into production DLL/SO exports).
 * Note: On Win32, InitializeSRWLock/ReleaseSRWLockExclusive/Sleep return void and
 * DestroySRWLock does not exist; Win32 hooks model wrapper faults, not OS errors.
 */
#if defined(ARCX_INTERNAL_TESTS)
typedef enum arcx_plat_sync_fault_op {
    ARCX_PLAT_FAULT_MUTEX_ATTR_INIT = 0,
    ARCX_PLAT_FAULT_MUTEX_ATTR_SETTYPE,
    ARCX_PLAT_FAULT_MUTEX_ATTR_DESTROY,
    ARCX_PLAT_FAULT_MUTEX_INIT,
    ARCX_PLAT_FAULT_MUTEX_DESTROY,
    ARCX_PLAT_FAULT_MUTEX_TRYLOCK,
    ARCX_PLAT_FAULT_MUTEX_UNLOCK,
    ARCX_PLAT_FAULT_COND_ATTR_INIT,
    ARCX_PLAT_FAULT_COND_ATTR_SETCLOCK,
    ARCX_PLAT_FAULT_COND_ATTR_DESTROY,
    ARCX_PLAT_FAULT_COND_INIT,
    ARCX_PLAT_FAULT_COND_DESTROY,
    ARCX_PLAT_FAULT_COND_WAIT,
    ARCX_PLAT_FAULT_COND_TIMEDWAIT,
    ARCX_PLAT_FAULT_WAIT_SLICE,
    ARCX_PLAT_FAULT_SCHED_YIELD,
    ARCX_PLAT_FAULT_CLOCK_GETTIME,
    ARCX_PLAT_FAULT_CLOCK_QPF,
    ARCX_PLAT_FAULT_CLOCK_QPC,
    ARCX_PLAT_FAULT_OP_COUNT
} arcx_plat_sync_fault_op;

typedef int (*arcx_plat_sync_fault_fn)(
    arcx_plat_sync_fault_op op,
    uint32_t call_ordinal,
    int *out_err
);

typedef struct arcx_plat_sync_test_counters {
    uint32_t calls[ARCX_PLAT_FAULT_OP_COUNT];
} arcx_plat_sync_test_counters;

void arcx_plat_set_sync_fault_hook_for_test(arcx_plat_sync_fault_fn fn);
void arcx_plat_reset_sync_test_counters_for_test(void);
void arcx_plat_get_sync_test_counters_for_test(arcx_plat_sync_test_counters *out);
#endif /* ARCX_INTERNAL_TESTS */

#endif /* ARCX_PLATFORM_INTERNAL_H */
