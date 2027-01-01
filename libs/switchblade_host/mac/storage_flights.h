#pragma once
// One selected feed across the ABI, two independent walks behind it. Keep
// only the last screen of a detached walk. A finished, unread screen that is
// displaced goes to storage_kept.h: its tree may not have been saved.
// A displaced first count is parked (storage_parked.h) and goes on later.
// Counted: every size is on the screen and saved; a second pass reads what is shared.
@class SBStorageScan;
typedef enum { StorageVacant, StorageWalking, StorageCounted, StorageComplete } StoragePhase;
typedef struct {
    _Atomic uint64_t seq;
    StoragePhase phase;
    NSString *root;
    NSData *latest;
    CFAbsoluteTime finished; // when every size was on the screen, 0 before
    SBStorageScan *scan; // the first count while it runs, for storage_parked.h
} StorageFlight;
static void storage_park_locked(StorageFlight *flight);
static SBStorageScan *storage_unpark_locked(NSString *root, NSData **latest);
static void storage_resume_locked(StorageFlight *flight, SBStorageScan *s, NSData *latest);
static StorageFlight storage_flights[2];
static StorageFlight *storage_selected;
static _Atomic uint64_t storage_shown_seq; // the selected flight's walk, for its workers
static _Atomic bool storage_hidden; // the panel is closed
static _Atomic bool storage_left; // the panel is open on another page
// Nobody looks at Storage: a walk goes on with few workers in the background.
static inline bool storage_away(void) {
    return atomic_load_explicit(&storage_hidden, memory_order_relaxed) || atomic_load_explicit(&storage_left, memory_order_relaxed);
}
static uint64_t storage_generation;

// Hot worker cancellation test. All transitions and the final rename are
// serialized with storage_flights_mu; no worker takes it during traversal.
static inline bool storage_current(uint64_t seq) {
    return atomic_load_explicit(&storage_flights[0].seq, memory_order_relaxed) == seq ||
           atomic_load_explicit(&storage_flights[1].seq, memory_order_relaxed) == seq;
}

static void storage_reset_locked(StorageFlight *flight) {
    flight->seq = 0;
    flight->phase = StorageVacant;
    flight->root = nil;
    flight->latest = nil;
    flight->finished = 0;
    flight->scan = nil;
}

// The slot goes to another request; sizes that nobody read yet are kept.
static void storage_displace_locked(StorageFlight *flight) {
    storage_kept_put_locked(flight->root, flight->latest, flight->finished);
    storage_reset_locked(flight);
}

static NSUInteger storage_depth(NSString *root) {
    if ([root isEqualToString:@"/"] || [root isEqualToString:@"/System/Volumes/Data"]) return 0;
    return root.pathComponents.count;
}

// Both walks are busy: the asked place takes one of them, it never waits with
// an empty screen. A second pass goes first, its sizes are saved already. Then
// the deepest place, the least work to count again.
static StorageFlight *storage_yielding(void) {
    StorageFlight *a = &storage_flights[0], *b = &storage_flights[1];
    if ((a->phase == StorageCounted) != (b->phase == StorageCounted)) return a->phase == StorageCounted ? a : b;
    NSUInteger da = storage_depth(a->root), db = storage_depth(b->root);
    if (da != db) return da > db ? a : b;
    return storage_selected == a ? a : b;
}

// nil is an exclusive request (cancel, Clear, or confirmed Trash). A regular
// refresh supersedes its own generation, or the one that storage_yielding names.
// Without `resume` the caller starts a walk; with `ready` as well the sizes are
// there already and only the second pass is left. With `resume` the walk runs,
// or storage_wake has the count that was parked. `ready`: a screen waits.
static uint64_t storage_select(NSString *path, bool refresh, bool *resume, bool *ready) {
    NSString *root = path ? storage_place(path) : nil;
    pthread_mutex_lock(&storage_flights_mu);
    StorageFlight *next = NULL;
    for (unsigned i = 0; i < 2; i++) {
        StorageFlight *flight = &storage_flights[i];
        if (!root || (flight->phase == StorageComplete &&
            (refresh || !storage_cache_fresh(flight->finished, CFAbsoluteTimeGetCurrent()))))
            storage_displace_locked(flight);
        if ([flight->root isEqualToString:root]) {
            if (refresh) storage_reset_locked(flight);
            else {
                *resume = true;
                *ready = flight->latest != nil;
                next = flight;
                break;
            }
        }
        if (flight->phase == StorageVacant || (!next && (flight->phase == StorageComplete || !flight->root))) next = flight;
    }
    if (!next) next = storage_yielding();
    if (!*resume) {
        NSData *stood = nil;
        SBStorageScan *back = root && !refresh ? storage_unpark_locked(root, &stood) : nil;
        if (root) storage_park_locked(next);
        storage_displace_locked(next);
        next->seq = ++storage_generation;
        next->root = root;
        if (back) storage_resume_locked(next, back, stood);
        else if (root && !refresh) next->latest = storage_kept_take_locked(root, next->seq, &next->finished);
        *ready = next->latest != nil;
        *resume = back || (*ready && !storage_screen_sized(next->latest));
        next->phase = *resume && !back ? StorageComplete : StorageWalking;
    }
    storage_selected = next;
    uint64_t seq = next->seq;
    atomic_store_explicit(&storage_shown_seq, seq, memory_order_relaxed);
    pthread_mutex_unlock(&storage_flights_mu);
    return seq;
}

static uint64_t storage_next_seq(void) {
    bool resume = false, ready = false;
    return storage_select(nil, true, &resume, &ready);
}

// The sizes a new walk starts with, nil when it was superseded meanwhile.
static NSString *storage_seeded(uint64_t seq) {
    NSData *data = nil;
    pthread_mutex_lock(&storage_flights_mu);
    for (unsigned i = 0; i < 2; i++) if (storage_flights[i].seq == seq) data = storage_flights[i].latest;
    pthread_mutex_unlock(&storage_flights_mu);
    return data ? [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding] : nil;
}

// The first pass is done. False when the walk was superseded meanwhile.
static bool storage_counted(uint64_t seq) {
    bool found = false;
    pthread_mutex_lock(&storage_flights_mu);
    for (unsigned i = 0; i < 2; i++) {
        if (storage_flights[i].seq != seq || storage_flights[i].phase != StorageWalking) continue;
        storage_flights[i].phase = StorageCounted;
        found = true;
    }
    pthread_mutex_unlock(&storage_flights_mu);
    return found;
}

// End a walk that nobody waits for, unless it was chosen again meanwhile.
static bool storage_abandon(uint64_t seq) {
    bool ended = true;
    pthread_mutex_lock(&storage_flights_mu);
    for (unsigned i = 0; i < 2; i++) {
        if (storage_flights[i].seq != seq) continue;
        ended = storage_selected != &storage_flights[i];
        if (ended) storage_reset_locked(&storage_flights[i]);
    }
    pthread_mutex_unlock(&storage_flights_mu);
    return ended;
}

static void storage_publish(uint64_t host, uint64_t seq, NSString *text, bool terminal) {
    NSData *data = g2_utf8_data_lossy(text);
    bool notify = false;
    pthread_mutex_lock(&storage_flights_mu);
    for (unsigned i = 0; i < 2; i++) {
        StorageFlight *flight = &storage_flights[i];
        if (flight->seq != seq || (flight->phase != StorageWalking && flight->phase != StorageCounted)) continue;
        flight->latest = data;
        if (!flight->finished && (terminal || storage_screen_finished(data))) flight->finished = CFAbsoluteTimeGetCurrent();
        if (terminal) flight->phase = StorageComplete;
        if (terminal || storage_screen_finished(data)) flight->scan = nil;
        notify = flight == storage_selected;
    }
    pthread_mutex_unlock(&storage_flights_mu);
    if (notify) switchblade_desktop_notify_host(host, SWITCHBLADE_MENU_STORAGE_READY);
}

static uint64_t storage_selected_read(uint8_t *buf, uint64_t cap) {
    if (!buf || !cap) return 0;
    pthread_mutex_lock(&storage_flights_mu);
    NSData *data = storage_selected ? storage_selected->latest : nil;
    if (storage_selected && storage_selected->phase == StorageComplete) storage_reset_locked(storage_selected);
    pthread_mutex_unlock(&storage_flights_mu);
    if (!data.length) return 0;
    size_t n = g2_utf8_floor_rows(data.bytes, data.length, MIN(cap, 512u * 1024u - 1), true);
    if (n) memcpy(buf, data.bytes, n);
    return n;
}
