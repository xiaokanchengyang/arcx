#include "platform/platform.h"

#include <bcrypt.h>
#include <limits.h>

_Static_assert(sizeof(LONG64) == sizeof(uint64_t) && sizeof(LONG64) == 8,
               "Win32 LONG64 must be 64-bit");
_Static_assert(_Alignof(LONG64) == 8,
               "Win32 InterlockedIncrement64 requires 8-byte alignment");

static SRWLOCK g_arcx_win_once_lock = SRWLOCK_INIT;
static volatile LONG g_arcx_win_once_state = 0L; /* 0 = uninit, 1 = ready, -1 = failed */
static SRWLOCK g_arcx_win_clock_hook_lock = SRWLOCK_INIT;
static arcx_plat_monotonic_fn g_arcx_win_monotonic_hook = NULL;
static SRWLOCK g_arcx_win_rng_hook_lock = SRWLOCK_INIT;
static arcx_plat_random_fn g_arcx_win_random_hook = NULL;
_Alignas(8) static volatile LONG64 g_arcx_win_next_thread_uid = 0LL;

static ARCX_THREAD_LOCAL arcx_plat_sync_diag g_arcx_win_last_sync_diag = { 0, 0, 0u, { 0u, 0u, 0u } };
static ARCX_THREAD_LOCAL uint64_t g_arcx_win_thread_uid = 0u;

#if defined(ARCX_INTERNAL_TESTS)
static SRWLOCK g_arcx_win_sync_fault_lock = SRWLOCK_INIT;
static arcx_plat_sync_fault_fn g_arcx_win_sync_fault_hook = NULL;
static SRWLOCK g_arcx_win_sync_cnt_lock = SRWLOCK_INIT;
static uint32_t g_arcx_win_sync_call_counts[ARCX_PLAT_FAULT_OP_COUNT];

void arcx_plat_set_sync_fault_hook_for_test(arcx_plat_sync_fault_fn fn) {
    AcquireSRWLockExclusive(&g_arcx_win_sync_fault_lock);
    g_arcx_win_sync_fault_hook = fn;
    ReleaseSRWLockExclusive(&g_arcx_win_sync_fault_lock);
}

void arcx_plat_reset_sync_test_counters_for_test(void) {
    AcquireSRWLockExclusive(&g_arcx_win_sync_cnt_lock);
    memset(g_arcx_win_sync_call_counts, 0, sizeof(g_arcx_win_sync_call_counts));
    ReleaseSRWLockExclusive(&g_arcx_win_sync_cnt_lock);
}

void arcx_plat_get_sync_test_counters_for_test(arcx_plat_sync_test_counters *out) {
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof(*out));
    AcquireSRWLockShared(&g_arcx_win_sync_cnt_lock);
    memcpy(out->calls, g_arcx_win_sync_call_counts, sizeof(out->calls));
    ReleaseSRWLockShared(&g_arcx_win_sync_cnt_lock);
}

/* Note: Win32 InitializeSRWLock/ReleaseSRWLockExclusive/Sleep return void and
 * DestroySRWLock does not exist; fault hooks model wrapper faults, not OS errors. */
static int arcx_win_maybe_inject_fault(arcx_plat_sync_fault_op op, int *out_err) {
    uint32_t ordinal = 0u;
    arcx_plat_sync_fault_fn hook = NULL;

    AcquireSRWLockExclusive(&g_arcx_win_sync_cnt_lock);
    ordinal = g_arcx_win_sync_call_counts[op];
    g_arcx_win_sync_call_counts[op] = ordinal + 1u;
    ReleaseSRWLockExclusive(&g_arcx_win_sync_cnt_lock);

    AcquireSRWLockShared(&g_arcx_win_sync_fault_lock);
    hook = g_arcx_win_sync_fault_hook;
    ReleaseSRWLockShared(&g_arcx_win_sync_fault_lock);

    if (hook != NULL) {
        return hook(op, ordinal, out_err);
    }
    return 0;
}

/* Valid injected Win32 error codes are positive values fitting in int32_t. */
static DWORD arcx_win_norm_err(int err) {
    return (err > 0) ? (DWORD)err : ERROR_INVALID_PARAMETER;
}
#endif /* ARCX_INTERNAL_TESTS */

static void arcx_win_sync_diag_clear(void) {
    memset(&g_arcx_win_last_sync_diag, 0, sizeof(g_arcx_win_last_sync_diag));
}

const arcx_plat_sync_diag *arcx_plat_sync_get_last_diag(void) {
    return &g_arcx_win_last_sync_diag;
}

void arcx_plat_atomic_flag_init(arcx_plat_atomic_flag *flag, int32_t initial) {
    if (flag == NULL) {
        return;
    }
    (void)InterlockedExchange(&flag->value, initial ? 1L : 0L);
}

void arcx_plat_atomic_flag_set_release(arcx_plat_atomic_flag *flag) {
    if (flag == NULL) {
        return;
    }
    (void)InterlockedExchange(&flag->value, 1L);
}

int32_t arcx_plat_atomic_flag_load_acquire(const arcx_plat_atomic_flag *flag) {
    if (flag == NULL) {
        return 0;
    }
#if defined(__clang__) || defined(__GNUC__)
    LONG val = __atomic_load_n(&flag->value, __ATOMIC_ACQUIRE);
#else
    /* SDK winnt.h ReadAcquire takes LONG const volatile * (no const-discarding cast). */
    LONG val = ReadAcquire(&flag->value);
#endif
    return (val != 0L) ? 1 : 0;
}

void arcx_plat_atomic_flag_clear_seq(arcx_plat_atomic_flag *flag) {
    if (flag == NULL) {
        return;
    }
    (void)InterlockedExchange(&flag->value, 0L);
}

void arcx_plat_atomic_u32_init(arcx_plat_atomic_u32 *a, uint32_t initial) {
    if (a == NULL) {
        return;
    }
    (void)InterlockedExchange(&a->raw, arcx_u32_to_win32_long(initial));
}

uint32_t arcx_plat_atomic_u32_load_seq(arcx_plat_atomic_u32 *a) {
    if (a == NULL) {
        return 0u;
    }
    LONG prev = InterlockedCompareExchange(&a->raw, 0L, 0L);
    return arcx_win32_long_to_u32(prev);
}

int arcx_plat_atomic_u32_cas_seq(
    arcx_plat_atomic_u32 *a,
    uint32_t *expected,
    uint32_t desired
) {
    if (a == NULL || expected == NULL) {
        return 0;
    }
    LONG exp_l = arcx_u32_to_win32_long(*expected);
    LONG des_l = arcx_u32_to_win32_long(desired);
    LONG prev = InterlockedCompareExchange(&a->raw, des_l, exp_l);
    if (prev == exp_l) {
        return 1;
    }
    *expected = arcx_win32_long_to_u32(prev);
    return 0;
}

uint32_t arcx_plat_atomic_u32_inc_seq(arcx_plat_atomic_u32 *a) {
    if (a == NULL) {
        return 0u;
    }
    /* InterlockedIncrement returns the NEW incremented value (full barrier x64/ARM64). */
    LONG next = InterlockedIncrement(&a->raw);
    return arcx_win32_long_to_u32(next);
}

uint64_t arcx_plat_current_thread_uid(void) {
    if (g_arcx_win_thread_uid != 0u) {
        return g_arcx_win_thread_uid;
    }
    LONG64 next = InterlockedIncrement64(&g_arcx_win_next_thread_uid);
    uint64_t uid = 0u;
    memcpy(&uid, &next, sizeof(uid));
    g_arcx_win_thread_uid = uid;
    return uid;
}

int arcx_plat_mutex_init(arcx_plat_mutex *m) {
    arcx_win_sync_diag_clear();
    if (m == NULL) {
        g_arcx_win_last_sync_diag.primary_err = (int32_t)ERROR_INVALID_PARAMETER;
        SetLastError(ERROR_INVALID_PARAMETER);
        return ARCX_PLAT_INIT_ERR_CLEAN;
    }
    if (m->initialized != 0u) {
        g_arcx_win_last_sync_diag.primary_err = (int32_t)ERROR_INVALID_PARAMETER;
        SetLastError(ERROR_INVALID_PARAMETER);
        return ARCX_PLAT_INIT_ERR_LIVE_ROLLBACK_FAILED;
    }
#if defined(ARCX_INTERNAL_TESTS)
    int inj_err = 0;
    if (arcx_win_maybe_inject_fault(ARCX_PLAT_FAULT_MUTEX_INIT, &inj_err) != 0) {
        DWORD err = arcx_win_norm_err(inj_err);
        g_arcx_win_last_sync_diag.primary_err = (int32_t)err;
        SetLastError(err);
        return ARCX_PLAT_INIT_ERR_CLEAN;
    }
#endif
    /* Official initialization only; NEVER memset/ZeroMemory SRWLOCK. */
    InitializeSRWLock(&m->native);
    m->initialized = 1u;
    SetLastError(0);
    return ARCX_PLAT_INIT_OK;
}

int arcx_plat_mutex_destroy(arcx_plat_mutex *m) {
    if (m == NULL || m->initialized == 0u) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return -1;
    }
#if defined(ARCX_INTERNAL_TESTS)
    int inj_err = 0;
    if (arcx_win_maybe_inject_fault(ARCX_PLAT_FAULT_MUTEX_DESTROY, &inj_err) != 0) {
        /* Leave m->initialized unchanged on destroy failure. */
        SetLastError(arcx_win_norm_err(inj_err));
        return -1;
    }
#endif
    /* No DestroySRWLock syscall on Win32 and NO memset/ZeroMemory allowed. */
    m->initialized = 0u;
    SetLastError(0);
    return 0;
}

int arcx_plat_mutex_lock(arcx_plat_mutex *m) {
    if (m == NULL || m->initialized == 0u) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return -1;
    }
    AcquireSRWLockExclusive(&m->native);
    SetLastError(0);
    return 0;
}

arcx_plat_trylock_result arcx_plat_mutex_trylock(arcx_plat_mutex *m) {
    if (m == NULL || m->initialized == 0u) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return ARCX_PLAT_TRYLOCK_ERROR;
    }
    /* TryAcquireSRWLockExclusive returns BOOLEAN and never sets LastError. */
    if (TryAcquireSRWLockExclusive(&m->native) != 0) {
        return ARCX_PLAT_TRYLOCK_ACQUIRED;
    }
    return ARCX_PLAT_TRYLOCK_BUSY;
}

int arcx_plat_mutex_unlock(arcx_plat_mutex *m) {
    if (m == NULL || m->initialized == 0u) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return -1;
    }
#if defined(ARCX_INTERNAL_TESTS)
    int inj_err = 0;
    if (arcx_win_maybe_inject_fault(ARCX_PLAT_FAULT_MUTEX_UNLOCK, &inj_err) != 0) {
        SetLastError(arcx_win_norm_err(inj_err));
        return -1;
    }
#endif
    ReleaseSRWLockExclusive(&m->native);
    SetLastError(0);
    return 0;
}

int arcx_plat_cond_init(arcx_plat_cond *cond) {
    arcx_win_sync_diag_clear();
    if (cond == NULL) {
        g_arcx_win_last_sync_diag.primary_err = (int32_t)ERROR_INVALID_PARAMETER;
        SetLastError(ERROR_INVALID_PARAMETER);
        return ARCX_PLAT_INIT_ERR_CLEAN;
    }
    if (cond->initialized != 0u) {
        g_arcx_win_last_sync_diag.primary_err = (int32_t)ERROR_INVALID_PARAMETER;
        SetLastError(ERROR_INVALID_PARAMETER);
        return ARCX_PLAT_INIT_ERR_LIVE_ROLLBACK_FAILED;
    }
#if defined(ARCX_INTERNAL_TESTS)
    int inj_err = 0;
    if (arcx_win_maybe_inject_fault(ARCX_PLAT_FAULT_COND_INIT, &inj_err) != 0) {
        DWORD err = arcx_win_norm_err(inj_err);
        g_arcx_win_last_sync_diag.primary_err = (int32_t)err;
        SetLastError(err);
        return ARCX_PLAT_INIT_ERR_CLEAN;
    }
#endif
    /* Official initialization only; NEVER memset/ZeroMemory CONDITION_VARIABLE. */
    InitializeConditionVariable(&cond->native);
    cond->initialized = 1u;
    SetLastError(0);
    return ARCX_PLAT_INIT_OK;
}

int arcx_plat_cond_destroy(arcx_plat_cond *cond) {
    if (cond == NULL || cond->initialized == 0u) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return -1;
    }
#if defined(ARCX_INTERNAL_TESTS)
    int inj_err = 0;
    if (arcx_win_maybe_inject_fault(ARCX_PLAT_FAULT_COND_DESTROY, &inj_err) != 0) {
        SetLastError(arcx_win_norm_err(inj_err));
        return -1;
    }
#endif
    cond->initialized = 0u;
    SetLastError(0);
    return 0;
}

int arcx_plat_cond_signal(arcx_plat_cond *cond) {
    if (cond == NULL || cond->initialized == 0u) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return -1;
    }
    WakeConditionVariable(&cond->native);
    SetLastError(0);
    return 0;
}

int arcx_plat_cond_broadcast(arcx_plat_cond *cond) {
    if (cond == NULL || cond->initialized == 0u) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return -1;
    }
    WakeAllConditionVariable(&cond->native);
    SetLastError(0);
    return 0;
}

arcx_plat_wait_result arcx_plat_cond_wait(arcx_plat_cond *cond, arcx_plat_mutex *m) {
    if (cond == NULL || cond->initialized == 0u || m == NULL || m->initialized == 0u) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return ARCX_PLAT_WAIT_ERROR_PRECHECK;
    }
#if defined(ARCX_INTERNAL_TESTS)
    int inj_err = 0;
    if (arcx_win_maybe_inject_fault(ARCX_PLAT_FAULT_COND_WAIT, &inj_err) != 0) {
        SetLastError(arcx_win_norm_err(inj_err));
        return ARCX_PLAT_WAIT_ERROR_NATIVE;
    }
#endif
    SetLastError(ERROR_SUCCESS);
    if (SleepConditionVariableSRW(&cond->native, &m->native, INFINITE, 0UL) != 0) {
        SetLastError(0);
        return ARCX_PLAT_WAIT_SIGNALED;
    }
    return ARCX_PLAT_WAIT_ERROR_NATIVE;
}

arcx_plat_wait_result arcx_plat_cond_timedwait_ms(
    arcx_plat_cond *cond,
    arcx_plat_mutex *m,
    uint32_t timeout_ms
) {
    if (cond == NULL || cond->initialized == 0u ||
        m == NULL || m->initialized == 0u ||
        timeout_ms > ARCX_PLAT_WAIT_MAX_MS) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return ARCX_PLAT_WAIT_ERROR_PRECHECK;
    }
#if defined(ARCX_INTERNAL_TESTS)
    int inj_err = 0;
    if (arcx_win_maybe_inject_fault(ARCX_PLAT_FAULT_COND_TIMEDWAIT, &inj_err) != 0) {
        if (inj_err == (int)ERROR_TIMEOUT) {
            SetLastError(0);
            return ARCX_PLAT_WAIT_TIMEOUT;
        }
        SetLastError(arcx_win_norm_err(inj_err));
        return ARCX_PLAT_WAIT_ERROR_NATIVE;
    }
#endif
    SetLastError(ERROR_SUCCESS);
    if (SleepConditionVariableSRW(&cond->native, &m->native, (DWORD)timeout_ms, 0UL) != 0) {
        SetLastError(0);
        return ARCX_PLAT_WAIT_SIGNALED;
    }
    DWORD last = GetLastError();
    if (last == ERROR_TIMEOUT) {
        SetLastError(0);
        return ARCX_PLAT_WAIT_TIMEOUT;
    }
    return ARCX_PLAT_WAIT_ERROR_NATIVE;
}

void arcx_plat_thread_yield(void) {
    (void)SwitchToThread();
}

int arcx_plat_wait_slice_ms(uint32_t slice_ms) {
    if (slice_ms > ARCX_PLAT_WAIT_MAX_MS) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return -1;
    }
    if (slice_ms == 0u) {
        (void)SwitchToThread();
        SetLastError(0);
        return 0;
    }
#if defined(ARCX_INTERNAL_TESTS)
    int inj_err = 0;
    if (arcx_win_maybe_inject_fault(ARCX_PLAT_FAULT_WAIT_SLICE, &inj_err) != 0) {
        SetLastError(arcx_win_norm_err(inj_err));
        return -1;
    }
#endif
    /* Sleep(< tick res) may wake early or late; callers MUST track QPC elapsed time. */
    Sleep((DWORD)slice_ms);
    SetLastError(0);
    return 0;
}

int arcx_plat_global_init_once(arcx_plat_init_fn init_fn) {
    if (init_fn == NULL) {
        return -1;
    }

    if (InterlockedCompareExchange(&g_arcx_win_once_state, 0L, 0L) == 1L) {
        return 0;
    }

    AcquireSRWLockExclusive(&g_arcx_win_once_lock);
    if (InterlockedCompareExchange(&g_arcx_win_once_state, 0L, 0L) == 1L) {
        ReleaseSRWLockExclusive(&g_arcx_win_once_lock);
        return 0;
    }

    int rc = init_fn();
    (void)InterlockedExchange(&g_arcx_win_once_state, (rc == 0) ? 1L : -1L);
    ReleaseSRWLockExclusive(&g_arcx_win_once_lock);

    return (rc == 0) ? 0 : -1;
}

void arcx_plat_set_monotonic_hook_for_test(arcx_plat_monotonic_fn fn) {
    AcquireSRWLockExclusive(&g_arcx_win_clock_hook_lock);
    g_arcx_win_monotonic_hook = fn;
    ReleaseSRWLockExclusive(&g_arcx_win_clock_hook_lock);
}

/*
 * Returns monotonic nanoseconds (>= 1u) on success, or 0u on failure.
 * Native OS API failures (QueryPerformanceFrequency()/QueryPerformanceCounter()
 * returning FALSE) keep the Win32 error domain and preserve the real
 * GetLastError() verbatim (zero if the OS did not set one). Non-API
 * validation/overflow failures deliberately call SetLastError(ERROR_SUCCESS)
 * (ARCX_OS_ERR_DOMAIN_NONE / 0), never synthesizing fake Win32 error codes.
 */
uint64_t arcx_plat_monotonic_now_ns(void) {
    arcx_plat_monotonic_fn hook = NULL;
    AcquireSRWLockShared(&g_arcx_win_clock_hook_lock);
    hook = g_arcx_win_monotonic_hook;
    ReleaseSRWLockShared(&g_arcx_win_clock_hook_lock);

    /* Clear stale caller LastError before executing test hook or QPF/QPC. */
    SetLastError(ERROR_SUCCESS);
    if (hook != NULL) {
        uint64_t hooked_ns = hook();
        if (hooked_ns != 0u) {
            SetLastError(ERROR_SUCCESS);
        }
        return hooked_ns;
    }

    LARGE_INTEGER freq;
    LARGE_INTEGER counter;
#if defined(ARCX_INTERNAL_TESTS)
    int inj_err = 0;
    if (arcx_win_maybe_inject_fault(ARCX_PLAT_FAULT_CLOCK_QPF, &inj_err) != 0) {
        SetLastError(arcx_win_norm_err(inj_err));
        return 0u;
    }
    SetLastError(ERROR_SUCCESS);
#endif
    if (!QueryPerformanceFrequency(&freq)) {
        /* Preserve the Win32 error code produced by QueryPerformanceFrequency(). */
        return 0u;
    }
    if (freq.QuadPart <= 0) {
        SetLastError(ERROR_SUCCESS);
        return 0u;
    }
#if defined(ARCX_INTERNAL_TESTS)
    inj_err = 0;
    if (arcx_win_maybe_inject_fault(ARCX_PLAT_FAULT_CLOCK_QPC, &inj_err) != 0) {
        SetLastError(arcx_win_norm_err(inj_err));
        return 0u;
    }
#endif
    SetLastError(ERROR_SUCCESS);
    if (!QueryPerformanceCounter(&counter)) {
        /* Preserve the Win32 error code produced by QueryPerformanceCounter(). */
        return 0u;
    }
    if (counter.QuadPart < 0) {
        SetLastError(0);
        return 0u;
    }
    uint64_t q = (uint64_t)counter.QuadPart;
    uint64_t f = (uint64_t)freq.QuadPart;
    uint64_t sec = q / f;
    uint64_t rem = q % f;
    if (sec > UINT64_MAX / UINT64_C(1000000000)) {
        SetLastError(0);
        return 0u;
    }
    uint64_t sec_ns = sec * UINT64_C(1000000000);
    uint64_t rem_ns = 0u;
    if (rem <= UINT64_MAX / UINT64_C(1000000000)) {
        rem_ns = (rem * UINT64_C(1000000000)) / f;
    } else {
        uint64_t f_mhz = f / UINT64_C(1000000);
        rem_ns = (f_mhz > 0u) ? ((rem / f_mhz) * UINT64_C(1000)) : 0u;
        if (rem_ns > UINT64_C(999999999)) {
            rem_ns = UINT64_C(999999999);
        }
    }
    if (rem_ns > UINT64_MAX - sec_ns) {
        SetLastError(0);
        return 0u;
    }
    uint64_t total = sec_ns + rem_ns;
    SetLastError(0);
    return (total == 0u) ? 1u : total;
}

void arcx_plat_capture_os_error(arcx_os_error_domain *out_domain, int64_t *out_code) {
    DWORD last = GetLastError();
    if (out_domain != NULL) {
        *out_domain = (last != 0UL) ? ARCX_OS_ERR_DOMAIN_WIN32_ERROR : ARCX_OS_ERR_DOMAIN_NONE;
    }
    if (out_code != NULL) {
        *out_code = (int64_t)last;
    }
}

void arcx_plat_set_random_hook_for_test(arcx_plat_random_fn fn) {
    AcquireSRWLockExclusive(&g_arcx_win_rng_hook_lock);
    g_arcx_win_random_hook = fn;
    ReleaseSRWLockExclusive(&g_arcx_win_rng_hook_lock);
}

int arcx_plat_random_bytes(void *buf, size_t len) {
    if (buf == NULL && len > 0u) {
        return -1;
    }
    if (len == 0u) {
        return 0;
    }

    arcx_plat_random_fn hook = NULL;
    AcquireSRWLockShared(&g_arcx_win_rng_hook_lock);
    hook = g_arcx_win_random_hook;
    ReleaseSRWLockShared(&g_arcx_win_rng_hook_lock);
    if (hook != NULL) {
        return hook(buf, len);
    }

    if (len > (size_t)ULONG_MAX) {
        return -1;
    }
    NTSTATUS status = BCryptGenRandom(
        NULL,
        (PUCHAR)buf,
        (ULONG)len,
        BCRYPT_USE_SYSTEM_PREFERRED_RNG
    );
    return BCRYPT_SUCCESS(status) ? 0 : -1;
}
