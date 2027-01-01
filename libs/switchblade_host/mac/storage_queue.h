#pragma once
// The folders a walk still has to read, and how many workers may read them.
// A place's own folders go first, so every row stands on the screen while the
// sizes grow; below them the newest folder is next, which keeps the queue short.
static void storage_worker(SBStorageScan *s);

static size_t storage_queued(SBStorageScan *s) { return s->queue[0].len + s->queue[1].len; }

// A parked walk still takes the folders that its last ones hold.
static size_t storage_queue_push(SBStorageScan *s, StorageJob *jobs, size_t n) {
    if (!n) return 0;
    pthread_mutex_lock(&s->q_mu);
    StorageFate fate = storage_fate(s);
    if (s->stopped || fate == StorageOver) {
        s->stopped = true;
        pthread_cond_broadcast(&s->q_cv);
        pthread_mutex_unlock(&s->q_mu);
        for (size_t i = 0; i < n; i++) storage_job_release(&jobs[i], &s->open_dirs);
        return 0;
    }
    // One folder pushes all of its own at once, so a batch has one depth.
    int lane = jobs[0].depth == 1;
    size_t len = s->queue[lane].len, cap = s->queue[lane].cap;
    if (len + n > cap) {
        size_t ncap = cap ? cap : 64;
        while (ncap < len + n && ncap <= SIZE_MAX / (2 * sizeof(StorageJob))) ncap *= 2;
        StorageJob *ni = ncap >= len + n ? realloc(s->queue[lane].items, ncap * sizeof(StorageJob)) : NULL;
        if (!ni) {
            pthread_mutex_unlock(&s->q_mu);
            for (size_t i = 0; i < n; i++) storage_job_release(&jobs[i], &s->open_dirs);
            return n;
        }
        s->queue[lane].items = ni;
        s->queue[lane].cap = ncap;
    }
    memcpy(s->queue[lane].items + len, jobs, n * sizeof(StorageJob));
    s->queue[lane].len += n;
    size_t queued = storage_queued(s);
    unsigned idle = s->spawned > s->active ? s->spawned - s->active : 0;
    unsigned room = s->max_workers > s->spawned ? s->max_workers - s->spawned : 0;
    unsigned want = fate == StorageGoes && queued > idle ? (unsigned)MIN(queued - idle, (size_t)room) : 0;
    s->spawned += want;
    if (idle > 0) { if (n == 1) pthread_cond_signal(&s->q_cv); else pthread_cond_broadcast(&s->q_cv); }
    pthread_mutex_unlock(&s->q_mu);
    for (unsigned i = 0; i < want; i++)
        dispatch_group_async(s->jobs, s->worker_queue, ^{ storage_worker(s); });
    return 0;
}

// Start the workers for what is queued. Only while the walk has none.
static void storage_queue_start(SBStorageScan *s) {
    pthread_mutex_lock(&s->q_mu);
    unsigned n = (unsigned)MIN(storage_queued(s), (size_t)s->max_workers);
    s->active = 0;
    s->spawned = n;
    if (n) s->stopped = false;
    pthread_mutex_unlock(&s->q_mu);
    for (unsigned i = 0; i < n; i++)
        dispatch_group_async(s->jobs, s->worker_queue, ^{ storage_worker(s); });
}

// A parked walk holds no folder open: a disk can be ejected, and the other
// walks have the whole budget. Only while it has no workers.
static void storage_queue_close(SBStorageScan *s) {
    for (int l = 0; l < 2; l++) {
        size_t len = s->queue[l].len;
        for (size_t i = 0; i < len; i++) storage_job_close(&s->queue[l].items[i], &s->open_dirs);
        // The queue keeps room for its longest moment: give that back.
        StorageJob *less = len && len < s->queue[l].cap ? realloc(s->queue[l].items, len * sizeof(StorageJob)) : NULL;
        if (less) { s->queue[l].items = less; s->queue[l].cap = len; }
    }
    if (s->root_fd >= 0) close(s->root_fd);
    s->root_fd = -1;
    s->resumed = true;
}

// Workers while nobody looks. One takes under one core and about four times as
// long; two took up to 1.7 cores. Full speed is back when the person returns.
enum { STORAGE_AWAY_WORKERS = 1 };

// Workers allowed at this moment. Full width only for the place on the open
// page; a second pass and a place left behind get two, a page left or hidden one. 0:
// nobody waits and nothing would be kept, so the walk ends.
static unsigned storage_width(SBStorageScan *s) {
    bool away = storage_away();
    bool shown = atomic_load_explicit(&storage_shown_seq, memory_order_relaxed) == s->seq;
    if (!shown && (s->quiet || s->tree.dropped)) return 0;
    if (away) return STORAGE_AWAY_WORKERS;
    return s->quiet || !shown ? 2 : UINT_MAX;
}

static bool storage_queue_pop(SBStorageScan *s, StorageJob *out, bool finished_prev, bool wait) {
    pthread_mutex_lock(&s->q_mu);
    if (finished_prev && wait) s->active--;
    for (;;) {
        // The walk gave way: leave between two folders, the queue stays as it is.
        StorageFate fate = storage_fate(s);
        if (fate == StorageRests) {
            if (wait) s->spawned--;
            pthread_cond_broadcast(&s->q_cv);
            pthread_mutex_unlock(&s->q_mu);
            return false;
        }
        unsigned width = storage_width(s);
        // A second pass that ends here settles its sized screen as it is.
        if (!width && (s->quiet || storage_abandon(s->seq))) {
            atomic_store_explicit(&s->failed, true, memory_order_relaxed);
            s->stopped = true;
        }
        if (s->stopped || fate == StorageOver) {
            s->stopped = true;
            pthread_cond_broadcast(&s->q_cv);
            pthread_mutex_unlock(&s->q_mu);
            return false;
        }
        size_t queued = storage_queued(s);
        unsigned others = s->active - (finished_prev && !wait ? 1 : 0);
        if (queued && others < width) {
            int lane = s->queue[1].len > 0;
            *out = s->queue[lane].items[--s->queue[lane].len];
            if (!finished_prev || wait) s->active++;
            pthread_mutex_unlock(&s->q_mu);
            return true;
        }
        if (!wait) { pthread_mutex_unlock(&s->q_mu); return false; }
        if (!queued && s->active == 0) {
            s->stopped = true;
            pthread_cond_broadcast(&s->q_cv);
            pthread_mutex_unlock(&s->q_mu);
            return false;
        }
        // With work left this worker is one too many: look again soon, the
        // panel can open or the place can be chosen at any time.
        if (queued) (void)pthread_cond_timedwait_relative_np(&s->q_cv, &s->q_mu, &(struct timespec){ .tv_nsec = 50 * 1000 * 1000 });
        else pthread_cond_wait(&s->q_cv, &s->q_mu);
    }
}
