// The Linux OCR queue: one reading at a time, in order, none refused, and nothing left after the end.
//   clang -std=c11 -O1 -Wall -Wextra -Werror -Ilibs/gui2/linux tests/ocr_queue_test.c -lpthread -o .build/ocr_queue_test && .build/ocr_queue_test
#define _GNU_SOURCE
#include "ocr_queue.h"
#include <stdio.h>
#include <time.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)
#define JOBS 400

static _Atomic int g_running, g_most, g_done, g_out_of_order, g_stopped;

static void nap(long us) {
    struct timespec ts = { 0, us * 1000L };
    nanosleep(&ts, NULL);
}

static void read_quick(const SbOcrJob *job, const _Atomic bool *stop) {
    (void)stop;
    int now = atomic_fetch_add(&g_running, 1) + 1;
    if (now > atomic_load(&g_most)) atomic_store(&g_most, now);
    if (atoi(job->path) != atomic_load(&g_done)) atomic_fetch_add(&g_out_of_order, 1);
    nap(100);
    atomic_fetch_sub(&g_running, 1);
    atomic_fetch_add(&g_done, 1);
}

// A reading that lasts until it is told to stop, as a Tesseract that hangs.
static void read_forever(const SbOcrJob *job, const _Atomic bool *stop) {
    (void)job;
    atomic_fetch_add(&g_running, 1);
    while (!atomic_load(stop)) nap(1000);
    atomic_fetch_add(&g_stopped, 1);
}

int main(void) {
    static SbOcrQueue q = { .mu = PTHREAD_MUTEX_INITIALIZER, .cv = PTHREAD_COND_INITIALIZER, .read = read_quick };
    char path[1100];
    for (int i = 0; i < JOBS; i++) {
        int n = snprintf(path, sizeof(path), "%d", i);
        CHECK(sb_ocr_queue_add(&q, 1, (const uint8_t *)path, (uint64_t)n));
    }
    for (int i = 0; i < 20000 && atomic_load(&g_done) < JOBS; i++) nap(1000);
    CHECK(atomic_load(&g_done) == JOBS && atomic_load(&g_most) == 1 && atomic_load(&g_out_of_order) == 0);
    // A path that would be cut is refused: its answer could not be matched.
    memset(path, 'a', sizeof(path));
    CHECK(!sb_ocr_queue_add(&q, 1, (const uint8_t *)path, 1024) && !sb_ocr_queue_add(&q, 1, NULL, 0));
    sb_ocr_queue_end(&q);
    sb_ocr_queue_end(&q);
    CHECK(!sb_ocr_queue_add(&q, 1, (const uint8_t *)"1", 1));

    static SbOcrQueue hung = { .mu = PTHREAD_MUTEX_INITIALIZER, .cv = PTHREAD_COND_INITIALIZER, .read = read_forever };
    sb_ocr_queue_end(&hung); // never started: nothing to wait for
    for (int i = 0; i < 5; i++) CHECK(sb_ocr_queue_add(&hung, 1, (const uint8_t *)"x", 1));
    for (int i = 0; i < 20000 && atomic_load(&g_running) == 0; i++) nap(1000);
    sb_ocr_queue_end(&hung);
    CHECK(atomic_load(&g_running) == 1 && atomic_load(&g_stopped) == 1 && !hung.head);
    puts("ocr_queue_test: ok");
    return 0;
}
