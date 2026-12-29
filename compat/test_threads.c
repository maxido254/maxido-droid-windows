#define _POSIX_C_SOURCE 200112L
#include <sys/types.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "win_aligned_alloc.h"

static pthread_key_t tls_key;
static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t condition = PTHREAD_COND_INITIALIZER;
static int worker_finished;
static int worker_ok;

static void *worker(void *unused) {
    (void)unused;
    int value = 42;
    int rc = pthread_setspecific(tls_key, &value);
    int *stored = (int *)pthread_getspecific(tls_key);

    pthread_mutex_lock(&mutex);
    worker_ok = (rc == 0 && stored != NULL && *stored == 42);
    worker_finished = 1;
    pthread_cond_signal(&condition);
    pthread_mutex_unlock(&mutex);
    return NULL;
}

int main(void) {
    void *aligned = NULL;
    pthread_t thread;
    int rc;

    rc = art_posix_memalign(&aligned, 64, 256);
    if (rc != 0 || aligned == NULL || ((uintptr_t)aligned % 64) != 0) {
        puts("FAIL paired aligned allocation");
        if (aligned != NULL) art_aligned_free(aligned);
        return 1;
    }
    art_aligned_free(aligned);

    if (pthread_key_create(&tls_key, NULL) != 0) {
        puts("FAIL pthread_key_create");
        return 1;
    }
    if (pthread_create(&thread, NULL, worker, NULL) != 0) {
        puts("FAIL pthread_create");
        pthread_key_delete(tls_key);
        return 1;
    }

    pthread_mutex_lock(&mutex);
    while (!worker_finished) pthread_cond_wait(&condition, &mutex);
    pthread_mutex_unlock(&mutex);

    rc = pthread_join(thread, NULL);
    pthread_key_delete(tls_key);
    if (rc != 0 || !worker_ok) {
        puts("FAIL pthread/TLS");
        return 1;
    }
    puts("PASS pthread/TLS/paired aligned allocation");
    return 0;
}
