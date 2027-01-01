// One reader with a queue: jobs run one at a time, in the order asked, on a single worker thread that
// starts with the first job. Only POSIX threads, so tests/ocr_queue_test.c runs on every system.
// The queue refuses nothing while it runs: the app keeps at most OCR_AUTO_MAX automatic readings
// waiting (src/ocr/ocr_clip.blood), so a reading a person asked for always gets its place.
#pragma once

#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef struct SbOcrJob {
    struct SbOcrJob *next;
    uint64_t         host;
    char             path[1024];
} SbOcrJob;

typedef struct {
    pthread_mutex_t mu;
    pthread_cond_t  cv;
    // Reads one job on the worker thread; a long read watches stop.
    void          (*read)(const SbOcrJob *job, const _Atomic bool *stop);
    SbOcrJob       *head;
    SbOcrJob       *tail;
    pthread_t       worker;
    pid_t           owner; // the process that runs the worker: a forked copy has none to wait for
    bool            started;
    _Atomic bool    stop;
} SbOcrQueue;

static void *sb_ocr_queue_run(void *arg) {
    SbOcrQueue *q = (SbOcrQueue *)arg;
    for (;;) {
        pthread_mutex_lock(&q->mu);
        while (!q->head && !atomic_load(&q->stop)) pthread_cond_wait(&q->cv, &q->mu);
        if (atomic_load(&q->stop)) {
            pthread_mutex_unlock(&q->mu);
            return NULL;
        }
        SbOcrJob *job = q->head;
        q->head = job->next;
        if (!q->head) q->tail = NULL;
        pthread_mutex_unlock(&q->mu);
        q->read(job, &q->stop);
        free(job);
    }
}

// Adds one job at the end. False when the path does not fit, memory or the thread is missing, or the
// queue has ended. The path is kept whole: answers are matched by it.
static bool sb_ocr_queue_add(SbOcrQueue *q, uint64_t host, const uint8_t *path, uint64_t len) {
    if (!path || len == 0u || len >= sizeof(((SbOcrJob *)0)->path)) return false;
    SbOcrJob *job = (SbOcrJob *)calloc(1u, sizeof(*job));
    if (!job) return false;
    job->host = host;
    memcpy(job->path, path, (size_t)len);
    pthread_mutex_lock(&q->mu);
    bool ok = !atomic_load(&q->stop);
    if (ok && !q->started) {
        ok = q->started = pthread_create(&q->worker, NULL, sb_ocr_queue_run, q) == 0;
        q->owner = getpid();
    }
    if (ok) {
        if (q->tail) q->tail->next = job;
        else q->head = job;
        q->tail = job;
        pthread_cond_signal(&q->cv);
    }
    pthread_mutex_unlock(&q->mu);
    if (!ok) free(job);
    return ok;
}

// Ends the queue for good: waiting jobs are dropped and the running one is told to stop, then waited for.
static void sb_ocr_queue_end(SbOcrQueue *q) {
    if (!q->started || q->owner != getpid()) return;
    pthread_mutex_lock(&q->mu);
    bool first = !atomic_exchange(&q->stop, true);
    pthread_cond_signal(&q->cv);
    pthread_mutex_unlock(&q->mu);
    if (!first || pthread_equal(q->worker, pthread_self())) return;
    pthread_join(q->worker, NULL);
    while (q->head) {
        SbOcrJob *next = q->head->next;
        free(q->head);
        q->head = next;
    }
    q->tail = NULL;
}
