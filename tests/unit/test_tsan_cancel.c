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

typedef struct cancel_worker_arg {
    arcx_context *ctx;
    int32_t observed_cancel;
    uint64_t polls;
} cancel_worker_arg;

static void run_worker_poll(cancel_worker_arg *arg) {
    uint64_t iter = 0u;
    while (iter < UINT64_C(50000000)) {
        arcx_result_status st = arcx_context_check_checkpoint(arg->ctx, 0u, NULL);
        iter += 1u;
        if (st == ARCX_STATUS_CANCELLED) {
            arg->observed_cancel = 1;
            break;
        }
#if defined(_WIN32)
        if ((iter & 1023u) == 0u) SwitchToThread();
#else
        if ((iter & 1023u) == 0u) sched_yield();
#endif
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

    cancel_worker_arg arg;
    arg.ctx = ctx;
    arg.observed_cancel = 0;
    arg.polls = 0u;

#if defined(_WIN32)
    HANDLE th = CreateThread(NULL, 0, worker_entry, &arg, 0, NULL);
    if (th == NULL) {
        fprintf(stderr, "FAIL: CreateThread failed\n");
        arcx_context_destroy(ctx);
        return 1;
    }
    Sleep(5);
    for (int i = 0; i < 1000; i++) {
        arcx_context_request_cancel(ctx);
    }
    WaitForSingleObject(th, INFINITE);
    CloseHandle(th);
#else
    pthread_t th;
    if (pthread_create(&th, NULL, worker_entry, &arg) != 0) {
        fprintf(stderr, "FAIL: pthread_create failed\n");
        arcx_context_destroy(ctx);
        return 1;
    }
    for (int i = 0; i < 1000; i++) {
        arcx_context_request_cancel(ctx);
    }
    pthread_join(th, NULL);
#endif

    if (arg.observed_cancel != 1 || arcx_context_is_cancelled(ctx) != 1) {
        fprintf(stderr, "FAIL: worker did not observe cross-thread cancel\n");
        arcx_context_destroy(ctx);
        return 1;
    }

    /* Strictly AFTER joining/synchronizing all threads, destroy ctx */
    arcx_context_destroy(ctx);
    printf("[P1-02A CrossThreadCancel] polls=%llu PASS\n", (unsigned long long)arg.polls);
    return 0;
}
