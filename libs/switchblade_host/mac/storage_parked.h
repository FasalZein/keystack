#pragma once
// A first count that gave way to another place. It stops between two folders
// and keeps its totals, its rows, its set of hard links and the folders still
// to read; when its place is chosen again it goes on there under a new number.
// It ends after STORAGE_PARK_S, when a second count gives way, and when a
// rescan, a move to the Trash or Clear touches its place.
// All of it changes under storage_flights_mu. q_mu may be held before that
// lock, never after it.
// Memory: 40 bytes a folder, 11 to 23 a file (APFS names every file's data, so
// each has a key) and about 150 a queued folder. Two million folders with ten
// million files are 200 to 300 MB; above the limit the count ends, as before.
enum { STORAGE_PARK_S = 15 * 60 };
#ifndef STORAGE_PARK_BYTES
#define STORAGE_PARK_BYTES ((size_t)512 * 1024 * 1024)
#endif
typedef struct { SBStorageScan *scan; NSString *root; NSData *latest; CFAbsoluteTime at; } StorageParked;
static StorageParked storage_parked;

// A big count frees its memory away from the lock and the app's thread.
static void storage_parked_drop_locked(void) {
    SBStorageScan *old = storage_parked.scan;
    storage_parked = (StorageParked){0};
    if (old) dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{ (void)old; });
}

static bool storage_parked_old_locked(void) {
    CFAbsoluteTime age = CFAbsoluteTimeGetCurrent() - storage_parked.at;
    return age < 0 || age >= STORAGE_PARK_S;
}

static void storage_park_locked(StorageFlight *flight) {
    SBStorageScan *s = flight->scan;
    if (!s || storage_screen_finished(flight->latest) || s->tree.dropped ||
        atomic_load_explicit(&s->failed, memory_order_relaxed)) return;
    storage_parked_drop_locked();
    storage_parked = (StorageParked){ s, flight->root, flight->latest, CFAbsoluteTimeGetCurrent() };
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (STORAGE_PARK_S + 1) * (int64_t)NSEC_PER_SEC),
                   dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
        pthread_mutex_lock(&storage_flights_mu);
        if (storage_parked.scan && storage_parked_old_locked()) storage_parked_drop_locked();
        pthread_mutex_unlock(&storage_flights_mu);
    });
}

// The parked count of this place, no longer parked. Its caller gives it a slot.
static SBStorageScan *storage_unpark_locked(NSString *root, NSData **latest) {
    if (!storage_parked.scan || ![storage_parked.root isEqualToString:root]) return nil;
    if (storage_parked_old_locked() || atomic_load_explicit(&storage_parked.scan->failed, memory_order_relaxed)) {
        storage_parked_drop_locked();
        return nil;
    }
    SBStorageScan *s = storage_parked.scan;
    *latest = storage_parked.latest;
    storage_parked = (StorageParked){0};
    return s;
}

// The last screen of a parked count as the first one of request `seq`.
static NSData *storage_renumber(NSData *screen, uint64_t seq) {
    const char *text = screen.bytes, *tab = text ? memchr(text, '\t', screen.length) : NULL;
    if (!tab) return nil;
    NSMutableData *out = [[[NSString stringWithFormat:@"%llu", seq] dataUsingEncoding:NSUTF8StringEncoding] mutableCopy];
    [out appendBytes:tab length:screen.length - (size_t)(tab - text)];
    return out;
}

static void storage_resume_locked(StorageFlight *flight, SBStorageScan *s, NSData *latest) {
    flight->scan = s;
    flight->latest = storage_renumber(latest, flight->seq);
    s->seq = flight->seq;
}

static void storage_parked_near_locked(NSString *place) {
    if (storage_parked.scan && (storage_within(place, storage_parked.root) || storage_within(storage_parked.root, place)))
        storage_parked_drop_locked();
}

// Does this walk read on, stop between two folders, or end? Only a walk that
// lost its slot takes the lock.
typedef enum { StorageGoes, StorageRests, StorageOver } StorageFate;
static StorageFate storage_fate(SBStorageScan *s) {
    if (storage_current(s->seq)) return StorageGoes;
    pthread_mutex_lock(&storage_flights_mu);
    StorageFate fate = storage_parked.scan == s ? StorageRests : storage_current(s->seq) ? StorageGoes : StorageOver;
    pthread_mutex_unlock(&storage_flights_mu);
    return fate;
}

// From here on the count can be parked. False when it lost its slot already.
static bool storage_own(SBStorageScan *s) {
    bool found = false;
    pthread_mutex_lock(&storage_flights_mu);
    for (unsigned i = 0; i < 2; i++) if (storage_flights[i].seq == s->seq) { storage_flights[i].scan = s; found = true; }
    pthread_mutex_unlock(&storage_flights_mu);
    return found;
}

// Only while the walk has no workers.
static size_t storage_scan_bytes(SBStorageScan *s) {
    size_t n = s->tree.len * sizeof(StorageBranch);
    for (size_t i = 0; s->links && i < STORAGE_LINK_SHARDS; i++) n += s->links->shards[i].cap * sizeof(uint64_t);
    for (int l = 0; l < 2; l++) {
        n += s->queue[l].cap * sizeof(StorageJob);
        for (size_t i = 0; i < s->queue[l].len; i++) n += s->queue[l].items[i].rel_len + 1;
    }
    return n;
}

// The thread of a parked count leaves it. False when its place was chosen again meanwhile.
static bool storage_rest(SBStorageScan *s) {
    size_t bytes = storage_scan_bytes(s);
    pthread_mutex_lock(&storage_flights_mu);
    bool parked = storage_parked.scan == s, goes = storage_current(s->seq);
    if (parked && (bytes > STORAGE_PARK_BYTES || s->tree.dropped || atomic_load_explicit(&s->failed, memory_order_relaxed))) storage_parked_drop_locked();
    else if (parked) s->resting = true;
    pthread_mutex_unlock(&storage_flights_mu);
    return parked || !goes;
}

// The count of this request when it needs a thread again.
static SBStorageScan *storage_wake(uint64_t seq) {
    SBStorageScan *s = nil;
    pthread_mutex_lock(&storage_flights_mu);
    for (unsigned i = 0; i < 2; i++)
        if (storage_flights[i].seq == seq && storage_flights[i].scan && storage_flights[i].scan->resting) s = storage_flights[i].scan;
    if (s) s->resting = false;
    pthread_mutex_unlock(&storage_flights_mu);
    return s;
}

// Nobody heard the last screen of this count: it was parked, or chosen again, just before.
static bool storage_unheard(SBStorageScan *s) {
    pthread_mutex_lock(&storage_flights_mu);
    bool owned = storage_parked.scan == s || storage_flights[0].scan == s || storage_flights[1].scan == s;
    pthread_mutex_unlock(&storage_flights_mu);
    return owned;
}

// This count cannot go on: its folder is gone or is another one. True when its place still waits for sizes.
static bool storage_forget(SBStorageScan *s) {
    pthread_mutex_lock(&storage_flights_mu);
    if (storage_parked.scan == s) storage_parked_drop_locked();
    for (unsigned i = 0; i < 2; i++) if (storage_flights[i].scan == s) storage_flights[i].scan = nil;
    bool waits = storage_current(s->seq);
    pthread_mutex_unlock(&storage_flights_mu);
    return waits;
}
