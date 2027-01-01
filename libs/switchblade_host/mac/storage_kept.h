#pragma once
// Finished screens that lost their slot before the page read them. A tree that
// could not be saved (a full disk, a place too big) has no other copy. They
// answer the next choice of their place, for 15 minutes from the count, until
// a rescan or a move to the Trash touches the place, or Clear.
// A screen is about 45 kB with all its 512 rows and 576 children; long names
// can make it 800 kB. The oldest go first above 8 screens or 2 MB together.
enum { STORAGE_KEPT = 8, STORAGE_KEPT_BYTES = 2 * 1024 * 1024 };
typedef struct { NSString *root; NSData *screen; CFAbsoluteTime at; } StorageKept;
static StorageKept storage_kept[STORAGE_KEPT]; // oldest first, no gaps
static pthread_mutex_t storage_flights_mu = PTHREAD_MUTEX_INITIALIZER;

static bool storage_screen_is(NSData *screen, const char *status) {
    const char *p = screen.bytes, *tab = p ? memchr(p, '\t', screen.length) : NULL;
    size_t len = strlen(status);
    return tab && screen.length - (size_t)(tab + 1 - p) > len && !memcmp(tab + 1, status, len) && tab[1 + len] == '\t';
}
static bool storage_screen_sized(NSData *screen) { return storage_screen_is(screen, "sized"); }
static bool storage_screen_finished(NSData *screen) { return storage_screen_sized(screen) || storage_screen_is(screen, "done"); }

static void storage_kept_remove_locked(unsigned i) {
    for (; i + 1 < STORAGE_KEPT; i++) storage_kept[i] = storage_kept[i + 1];
    storage_kept[STORAGE_KEPT - 1] = (StorageKept){0};
}

static void storage_kept_put_locked(NSString *root, NSData *screen, CFAbsoluteTime at) {
    if (!root || !storage_screen_finished(screen) || screen.length > STORAGE_KEPT_BYTES ||
        !storage_cache_fresh(at, CFAbsoluteTimeGetCurrent())) return;
    for (unsigned i = 0; i < STORAGE_KEPT && storage_kept[i].root; i++)
        if ([storage_kept[i].root isEqualToString:root]) storage_kept_remove_locked(i--);
    for (;;) {
        unsigned n = 0;
        size_t bytes = screen.length;
        while (n < STORAGE_KEPT && storage_kept[n].root) bytes += storage_kept[n++].screen.length;
        if (n < STORAGE_KEPT && bytes <= STORAGE_KEPT_BYTES) {
            storage_kept[n] = (StorageKept){ root, screen, at };
            return;
        }
        storage_kept_remove_locked(0);
    }
}

// The kept screen of this place as the answer of request `seq`, with the date
// of its count.
static NSData *storage_kept_take_locked(NSString *root, uint64_t seq, CFAbsoluteTime *at) {
    for (unsigned i = 0; i < STORAGE_KEPT && storage_kept[i].root; i++) {
        if (![storage_kept[i].root isEqualToString:root]) continue;
        StorageKept kept = storage_kept[i];
        storage_kept_remove_locked(i);
        if (!storage_cache_fresh(kept.at, CFAbsoluteTimeGetCurrent())) return nil;
        const char *text = kept.screen.bytes, *end = memchr(text, '\n', kept.screen.length);
        NSUInteger len = end ? (NSUInteger)(end - text) : kept.screen.length;
        NSString *line = [[NSString alloc] initWithBytes:text length:len encoding:NSUTF8StringEncoding];
        NSMutableArray<NSString *> *head = [[line componentsSeparatedByString:@"\t"] mutableCopy];
        if (head.count < 7) return nil;
        head[0] = [NSString stringWithFormat:@"%llu", seq];
        if (head.count == 7) [head addObject:@"0:0:0"];
        if (head.count == 8) [head addObject:@"0"];
        if (head[8].longLongValue <= 0)
            head[8] = [NSString stringWithFormat:@"%lld", (long long)(kept.at + kCFAbsoluteTimeIntervalSince1970)];
        NSMutableData *out = [[[head componentsJoinedByString:@"\t"] dataUsingEncoding:NSUTF8StringEncoding] mutableCopy];
        [out appendBytes:text + len length:kept.screen.length - len];
        *at = kept.at;
        return out;
    }
    return nil;
}

static bool storage_within(NSString *path, NSString *folder) {
    return [folder isEqualToString:@"/"] || [folder isEqualToString:@"/System/Volumes/Data"] ||
           [path isEqualToString:folder] || [path hasPrefix:[folder stringByAppendingString:@"/"]];
}

static void storage_parked_near_locked(NSString *place); // storage_parked.h

// The place changed: forget it, what it holds and what holds it.
static void storage_kept_drop(NSString *path) {
    NSString *place = storage_place(path);
    pthread_mutex_lock(&storage_flights_mu);
    for (unsigned i = 0; i < STORAGE_KEPT && storage_kept[i].root; i++)
        if (storage_within(place, storage_kept[i].root) || storage_within(storage_kept[i].root, place))
            storage_kept_remove_locked(i--);
    storage_parked_near_locked(place);
    pthread_mutex_unlock(&storage_flights_mu);
}
