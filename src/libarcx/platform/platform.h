#ifndef ARCX_PLATFORM_INTERNAL_H
#define ARCX_PLATFORM_INTERNAL_H

/*
 * Internal Platform Primitives (NEVER include in include/arcx/).
 * Isolates POSIX (<stdatomic.h>/<pthread.h>/clock_gettime) and Windows
 * (Interlocked/SRWLOCK/QPC) differences from higher C11 core layers.
 */

#include <stddef.h>
#include <stdint.h>

#include "arcx/types.h"

#if !defined(_WIN32) && !defined(__STDC_NO_ATOMICS__)
#  include <stdatomic.h>
#endif

typedef struct arcx_plat_atomic_flag {
#if defined(_WIN32)
    volatile long value;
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

#endif /* ARCX_PLATFORM_INTERNAL_H */
