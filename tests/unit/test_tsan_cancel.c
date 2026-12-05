#include "arcx/arcx.h"

#include <stdio.h>

#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#else
#  include <pthread.h>
#  include <sched.h>
#endif

/*
 * Deterministic Cross-Thread Cancellation Stress Test (ZERO Sleep(), ZERO TSan suppressions):
 * 1. Worker performs initial uncancelled checkpoint polls, enters the active polling loop,
 *    and after >= 64 live polls signals `worker_polling_active = 1` via mutex + condvar.
 * 2. Main thread blocks deterministically on `worker_polling_active == 1` BEFORE firing
 *    1,000 repeated `arcx_context_request_cancel(ctx)` calls while worker continues polling.
 * 3. Worker observes `ARCX_STATUS_CANCELLED` (`ARCX_ERR_CANCELLED`) and exits.
 * 4. Main thread joins worker BEFORE `reset_cancel()` / `arcx_context_destroy(ctx)`.
 * 5. Repeats across 4 sequential joined rounds to guarantee deterministic concurrency overlap.
 */

typedef struct cancel_worker_arg {
    arcx_context *ctx;
    int32_t worker_polling_active;
    int32_t observed_cancel;
    int32_t unexpected_error;
    uint64_t polls;
#if defined(_WIN32)
    CRITICAL_SECTION sync_lock;
    CONDITION_VARIABLE sync_cv;
#else
    pthread_mutex_t sync_lock;
    pthread_cond_t sync_cv;
#endif
} cancel_worker_arg;

static void signal_worker_polling_active(cancel_worker_arg *arg) {
#if defined(_WIN32)
    EnterCriticalSection(&arg->sync_lock);
    arg->worker_polling_active = 1;
    WakeConditionVariable(&arg->sync_cv);
    LeaveCriticalSection(&arg->sync_lock);
#else
    pthread_mutex_lock(&arg->sync_lock);
    arg->worker_polling_active = 1;
    pthread_cond_signal(&arg->sync_cv);
    pthread_mutex_unlock(&arg->sync_lock);
#endif
}

static void wait_until_worker_polling(cancel_worker_arg *arg) {
#if defined(_WIN32)
    EnterCriticalSection(&arg->sync_lock);
    while (arg->worker_polling_active == 0) {
        SleepConditionVariableCS(&arg->sync_cv, &arg->sync_lock, INFINITE);
    }
    LeaveCriticalSection(&arg->sync_lock);
#else
    pthread_mutex_lock(&arg->sync_lock);
    while (arg->worker_polling_active == 0) {
        pthread_cond_wait(&arg->sync_cv, &arg->sync_lock);
    }
    pthread_mutex_unlock(&arg->sync_lock);
#endif
}

static void run_worker_poll(cancel_worker_arg *arg) {
    uint64_t iter = 0u;
    int signalled = 0;

    while (iter < UINT64_C(50000000)) {
        arcx_error *err = NULL;
        arcx_result_status st = arcx_context_check_checkpoint(arg->ctx, 0u, &err);
        iter += 1u;

        if (st == ARCX_STATUS_CANCELLED) {
            if (err == NULL || arcx_error_get_category(err) != ARCX_ERR_CANCELLED) {
                arg->unexpected_error = 1;
            }
            arcx_error_free(err);
            arg->observed_cancel = 1;
            break;
        }
        if (st != ARCX_STATUS_OK || err != NULL) {
            arcx_error_free(err);
            arg->unexpected_error = 1;
            break;
        }

        if (!signalled && iter >= 64u) {
            signal_worker_polling_active(arg);
            signalled = 1;
        }
#if defined(_WIN32)
        if ((iter & 1023u) == 0u) {
            SwitchToThread();
        }
#else
        if ((iter & 1023u) == 0u) {
            sched_yield();
        }
#endif
    }

    if (!signalled) {
        signal_worker_polling_active(arg);
    }
    arg->polls = iter;
}

#if defined(_WIN32)
static DWORD WINAPI worker_entry(LPVOID param) {
    run_worker_poll((cancel_worker_arg *)param);
    return 0;
}
#else
static void *worker_entry(void *param) {
    run_worker_poll((cancel_worker_arg *)param);
    return NULL;
}
#endif

int main(void) {
    arcx_error *err = NULL;
    arcx_context *ctx = arcx_context_create(NULL, &err);
    if (ctx == NULL || err != NULL) {
        fprintf(stderr, "FAIL: context create failed\n");
        arcx_error_free(err);
        return 1;
    }

    uint64_t total_polls = 0u;
    const int rounds = 4;

    for (int round = 0; round < rounds; round++) {
        if (round > 0) {
            if (arcx_context_reset_cancel(ctx, &err) != ARCX_STATUS_OK || err != NULL) {
                fprintf(stderr, "FAIL: reset_cancel between joined rounds failed\n");
                arcx_error_free(err);
                arcx_context_destroy(ctx);
                return 1;
            }
        }

        cancel_worker_arg arg;
        arg.ctx = ctx;
        arg.worker_polling_active = 0;
        arg.observed_cancel = 0;
        arg.unexpected_error = 0;
        arg.polls = 0u;
#if defined(_WIN32)
        InitializeCriticalSection(&arg.sync_lock);
        InitializeConditionVariable(&arg.sync_cv);
        HANDLE th = CreateThread(NULL, 0, worker_entry, &arg, 0, NULL);
        if (th == NULL) {
            fprintf(stderr, "FAIL: CreateThread failed\n");
            DeleteCriticalSection(&arg.sync_lock);
            arcx_context_destroy(ctx);
            return 1;
        }
        wait_until_worker_polling(&arg);
        for (int i = 0; i < 1000; i++) {
            arcx_context_request_cancel(ctx);
        }
        WaitForSingleObject(th, INFINITE);
        CloseHandle(th);
        DeleteCriticalSection(&arg.sync_lock);
#else
        if (pthread_mutex_init(&arg.sync_lock, NULL) != 0 ||
            pthread_cond_init(&arg.sync_cv, NULL) != 0) {
            fprintf(stderr, "FAIL: pthread sync init failed\n");
            arcx_context_destroy(ctx);
            return 1;
        }
        pthread_t th;
        if (pthread_create(&th, NULL, worker_entry, &arg) != 0) {
            fprintf(stderr, "FAIL: pthread_create failed\n");
            pthread_cond_destroy(&arg.sync_cv);
            pthread_mutex_destroy(&arg.sync_lock);
            arcx_context_destroy(ctx);
            return 1;
        }
        wait_until_worker_polling(&arg);
        for (int i = 0; i < 1000; i++) {
            arcx_context_request_cancel(ctx);
        }
        pthread_join(th, NULL);
        pthread_cond_destroy(&arg.sync_cv);
        pthread_mutex_destroy(&arg.sync_lock);
#endif

        if (arg.unexpected_error != 0 || arg.observed_cancel != 1 ||
            arg.polls < 64u || arcx_context_is_cancelled(ctx) != 1) {
            fprintf(stderr, "FAIL: round=%d observed=%d unexpected=%d polls=%llu\n",
                    round, arg.observed_cancel, arg.unexpected_error,
                    (unsigned long long)arg.polls);
            arcx_context_destroy(ctx);
            return 1;
        }
        total_polls += arg.polls;
    }

    /* Strictly AFTER joining/synchronizing all threads, destroy ctx */
    arcx_context_destroy(ctx);
    printf("[P1-02A CrossThreadCancel] rounds=%d total_polls=%llu PASS\n",
           rounds, (unsigned long long)total_polls);
    return 0;
}
