#define _POSIX_C_SOURCE 200809L

#include "platform/platform.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <time.h>
#include <unistd.h>
#if defined(__linux__)
#  include <sys/random.h>
#endif

static pthread_mutex_t g_arcx_once_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_arcx_clock_hook_mutex = PTHREAD_MUTEX_INITIALIZER;
static arcx_plat_monotonic_fn g_arcx_monotonic_hook = NULL;
static pthread_mutex_t g_arcx_rng_hook_mutex = PTHREAD_MUTEX_INITIALIZER;
static arcx_plat_random_fn g_arcx_random_hook = NULL;
#if !defined(__STDC_NO_ATOMICS__)
static atomic_int g_arcx_once_state = 0; /* 0 = uninit, 1 = ready, -1 = failed */
#else
static volatile int g_arcx_once_state = 0;
#endif

void arcx_plat_atomic_flag_init(arcx_plat_atomic_flag *flag, int32_t initial) {
    if (flag == NULL) {
        return;
    }
#if !defined(__STDC_NO_ATOMICS__)
    atomic_init(&flag->value, initial ? 1 : 0);
#else
    __atomic_store_n(&flag->value, initial ? 1 : 0, __ATOMIC_RELAXED);
#endif
}

void arcx_plat_atomic_flag_set_release(arcx_plat_atomic_flag *flag) {
    if (flag == NULL) {
        return;
    }
#if !defined(__STDC_NO_ATOMICS__)
    atomic_store_explicit(&flag->value, 1, memory_order_release);
#else
    __atomic_store_n(&flag->value, 1, __ATOMIC_RELEASE);
#endif
}

int32_t arcx_plat_atomic_flag_load_acquire(const arcx_plat_atomic_flag *flag) {
    if (flag == NULL) {
        return 0;
    }
#if !defined(__STDC_NO_ATOMICS__)
    return atomic_load_explicit((atomic_int *)&flag->value, memory_order_acquire) != 0 ? 1 : 0;
#else
    return __atomic_load_n(&flag->value, __ATOMIC_ACQUIRE) != 0 ? 1 : 0;
#endif
}

void arcx_plat_atomic_flag_clear_seq(arcx_plat_atomic_flag *flag) {
    if (flag == NULL) {
        return;
    }
#if !defined(__STDC_NO_ATOMICS__)
    atomic_store_explicit(&flag->value, 0, memory_order_release);
#else
    __atomic_store_n(&flag->value, 0, __ATOMIC_RELEASE);
#endif
}

int arcx_plat_global_init_once(arcx_plat_init_fn init_fn) {
    if (init_fn == NULL) {
        return -1;
    }

#if !defined(__STDC_NO_ATOMICS__)
    if (atomic_load_explicit(&g_arcx_once_state, memory_order_acquire) == 1) {
        return 0;
    }
#else
    if (__atomic_load_n(&g_arcx_once_state, __ATOMIC_ACQUIRE) == 1) {
        return 0;
    }
#endif

    if (pthread_mutex_lock(&g_arcx_once_mutex) != 0) {
        return -1;
    }

#if !defined(__STDC_NO_ATOMICS__)
    if (atomic_load_explicit(&g_arcx_once_state, memory_order_relaxed) == 1) {
        pthread_mutex_unlock(&g_arcx_once_mutex);
        return 0;
    }
#else
    if (__atomic_load_n(&g_arcx_once_state, __ATOMIC_RELAXED) == 1) {
        pthread_mutex_unlock(&g_arcx_once_mutex);
        return 0;
    }
#endif

    int rc = init_fn();
    int next_state = (rc == 0) ? 1 : -1;

#if !defined(__STDC_NO_ATOMICS__)
    atomic_store_explicit(&g_arcx_once_state, next_state, memory_order_release);
#else
    __atomic_store_n(&g_arcx_once_state, next_state, __ATOMIC_RELEASE);
#endif

    pthread_mutex_unlock(&g_arcx_once_mutex);
    return (rc == 0) ? 0 : -1;
}

void arcx_plat_set_monotonic_hook_for_test(arcx_plat_monotonic_fn fn) {
    if (pthread_mutex_lock(&g_arcx_clock_hook_mutex) == 0) {
        g_arcx_monotonic_hook = fn;
        pthread_mutex_unlock(&g_arcx_clock_hook_mutex);
    }
}

uint64_t arcx_plat_monotonic_now_ns(void) {
    arcx_plat_monotonic_fn hook = NULL;
    if (pthread_mutex_lock(&g_arcx_clock_hook_mutex) == 0) {
        hook = g_arcx_monotonic_hook;
        pthread_mutex_unlock(&g_arcx_clock_hook_mutex);
    }
    if (hook != NULL) {
        return hook();
    }

    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0u;
    }
    if (ts.tv_sec < 0 || ts.tv_nsec < 0 || ts.tv_nsec >= 1000000000L) {
        return 0u;
    }
    uint64_t sec = (uint64_t)ts.tv_sec;
    uint64_t nsec = (uint64_t)ts.tv_nsec;
    if (sec > (UINT64_MAX - nsec) / UINT64_C(1000000000)) {
        return 0u;
    }
    uint64_t total = (sec * UINT64_C(1000000000)) + nsec;
    return (total == 0u) ? 1u : total;
}

void arcx_plat_capture_os_error(arcx_os_error_domain *out_domain, int64_t *out_code) {
    int saved = errno;
    if (out_domain != NULL) {
        *out_domain = (saved != 0) ? ARCX_OS_ERR_DOMAIN_POSIX_ERRNO : ARCX_OS_ERR_DOMAIN_NONE;
    }
    if (out_code != NULL) {
        *out_code = (int64_t)saved;
    }
}

void arcx_plat_set_random_hook_for_test(arcx_plat_random_fn fn) {
    if (pthread_mutex_lock(&g_arcx_rng_hook_mutex) == 0) {
        g_arcx_random_hook = fn;
        pthread_mutex_unlock(&g_arcx_rng_hook_mutex);
    }
}

int arcx_plat_random_bytes(void *buf, size_t len) {
    if (buf == NULL && len > 0u) {
        return -1;
    }
    if (len == 0u) {
        return 0;
    }

    arcx_plat_random_fn hook = NULL;
    if (pthread_mutex_lock(&g_arcx_rng_hook_mutex) == 0) {
        hook = g_arcx_random_hook;
        pthread_mutex_unlock(&g_arcx_rng_hook_mutex);
    }
    if (hook != NULL) {
        return hook(buf, len);
    }

    uint8_t *out = (uint8_t *)buf;
    size_t off = 0u;

#if defined(__linux__)
    int use_dev_urandom = 0;
    while (off < len) {
        ssize_t n = getrandom(out + off, len - off, 0u);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            if (errno == ENOSYS) {
                use_dev_urandom = 1;
                break;
            }
            return -1;
        }
        if (n == 0) {
            return -1;
        }
        off += (size_t)n;
    }
    if (!use_dev_urandom) {
        return (off == len) ? 0 : -1;
    }
#endif

    int fd = -1;
    do {
        fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    } while (fd < 0 && errno == EINTR);
    if (fd < 0) {
        return -1;
    }

    while (off < len) {
        ssize_t n = read(fd, out + off, len - off);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            (void)close(fd);
            return -1;
        }
        if (n == 0) {
            (void)close(fd);
            return -1;
        }
        off += (size_t)n;
    }

    if (close(fd) != 0) {
        return -1;
    }
    return 0;
}
