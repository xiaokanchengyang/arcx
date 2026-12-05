#ifndef WIN32_LEAN_AND_MEAN
#  define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "platform/platform.h"

static SRWLOCK g_arcx_win_once_lock = SRWLOCK_INIT;
static volatile long g_arcx_win_once_state = 0L; /* 0 = uninit, 1 = ready, -1 = failed */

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
    LONG val = InterlockedCompareExchange((volatile long *)&flag->value, 0L, 0L);
    return (val != 0L) ? 1 : 0;
}

void arcx_plat_atomic_flag_clear_seq(arcx_plat_atomic_flag *flag) {
    if (flag == NULL) {
        return;
    }
    (void)InterlockedExchange(&flag->value, 0L);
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

uint64_t arcx_plat_monotonic_now_ns(void) {
    LARGE_INTEGER freq;
    LARGE_INTEGER counter;
    if (!QueryPerformanceFrequency(&freq) || freq.QuadPart <= 0) {
        return 0;
    }
    if (!QueryPerformanceCounter(&counter) || counter.QuadPart < 0) {
        return 0;
    }
    uint64_t q = (uint64_t)counter.QuadPart;
    uint64_t f = (uint64_t)freq.QuadPart;
    uint64_t sec = q / f;
    uint64_t rem = q % f;
    return (sec * UINT64_C(1000000000)) + ((rem * UINT64_C(1000000000)) / f);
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
