// Two jobs for the model check storage-lanes-verify, on the real storage_flights.h and storage_mac.m:
// 1. With CONFORM_TRACE_DIR set: drive the two slots in random orders and write each step as a trace that
//    everystate conform checks against LanesTrace.tla. The slots, the screens and the notices are the code's
//    own; which stage a walk is in is chosen here, because no thread walks a disk in this job.
// 2. Replay, on made-up folders, the orders of events that once broke the native half.
#import <Foundation/Foundation.h>
#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <sys/attr.h>
#include <sys/stat.h>
#include <unistd.h>
#include "switchblade_internal.h"
#include "switchblade_mac_util.h"

static _Atomic uint64_t held_inode;
static int hook_bulk(int fd, struct attrlist *req, void *buf, size_t cap, uint64_t opts) {
    struct stat st;
    assert(fstat(fd, &st) == 0);
    while (held_inode == st.st_ino) usleep(1000);
    return getattrlistbulk(fd, req, buf, cap, opts);
}
#define getattrlistbulk(fd, req, buf, cap, opts) hook_bulk(fd, req, buf, cap, opts)
#include "storage_mac.m"
#undef getattrlistbulk

static _Atomic bool event;
uint64_t switchblade_desktop_live_host(uint64_t host) { return host; }
void switchblade_desktop_notify_host(uint64_t host, int32_t code) {
    assert(host == 1 && code == SWITCHBLADE_MENU_STORAGE_READY);
    event = true;
}

// --- 1. traces ---------------------------------------------------------------------------------------------
static NSString *const names[4] = { @"disk", @"home", @"folder", @"deep" };
static NSString *const paths[4] = { @"/System/Volumes/Data", @"/Users/demo", @"/Users/demo/folder", @"/Users/demo/folder/deep" };
typedef enum { WNone, WOpen, WCount, WLeaving, WSave, WSized, WMark, WQuiet, WOver } Stage;
enum { GENS = 80 };
static Stage stage[GENS + 2];
static bool waited[GENS + 2]; // it was parked: it ends without a step of its own
static int counts[GENS + 2], chosen_again, answered, went_on;
static FILE *trace;

static const char *phase_name(StoragePhase p) {
    return p == StorageVacant ? "Vacant" : p == StorageWalking ? "Walking" : p == StorageCounted ? "Counted" : "Complete";
}
static NSString *root_name(NSString *root) {
    for (int i = 0; i < 4; i++) if ([root isEqualToString:paths[i]]) return names[i];
    assert(root == nil);
    return @"none";
}
static void observe(NSString *action, NSString *params) {
    NSMutableString *out = [NSMutableString stringWithString:@"{"];
    if (action) [out appendFormat:@"\"action\":\"%@\",", action];
    if (params) [out appendFormat:@"\"params\":[%@],", params];
    [out appendString:@"\"state\":{\"fl\":["];
    for (int i = 0; i < 2; i++) {
        StorageFlight *f = &storage_flights[i];
        NSString *seq = @"0", *st = @"none", *of = @"none";
        if (f->latest) {
            NSString *text = [[NSString alloc] initWithData:f->latest encoding:NSUTF8StringEncoding];
            NSArray<NSString *> *part = [text componentsSeparatedByString:@"\t"];
            seq = part[0]; st = part[1]; of = part[2];
        }
        bool old = f->phase == StorageComplete && !storage_cache_fresh(f->finished, CFAbsoluteTimeGetCurrent());
        [out appendFormat:@"%s{\"seq\":%llu,\"phase\":\"%s\",\"root\":\"%@\",\"latest\":{\"seq\":%@,\"st\":\"%@\",\"of\":\"%@\"},\"old\":%s}",
            i ? "," : "", (uint64_t)f->seq, phase_name(f->phase), root_name(f->root), seq, st, of, old ? "true" : "false"];
    }
    [out appendFormat:@"],\"sel\":%d,\"gen\":%llu,\"event\":%s}}\n",
        storage_selected ? (int)(storage_selected - storage_flights) + 1 : 0, storage_generation, event ? "true" : "false"];
    fputs(out.UTF8String, trace);
}
static void say(uint64_t s, NSString *st, bool terminal) {
    storage_publish(1, s, [NSString stringWithFormat:@"%llu\t%@\t%@\t0\t0\t0\t0\n", s, st, names[counts[s]]], terminal);
}

// A count without a thread: storage_select parks it and finds it again as a real one.
static void own(uint64_t s) {
    SBStorageScan *walk = [SBStorageScan new];
    walk->seq = s;
    walk->root_fd = -1;
    assert(storage_own(walk));
}
static SBStorageScan *scan_of(uint64_t s) {
    for (int i = 0; i < 2; i++) if (storage_flights[i].seq == s) return storage_flights[i].scan;
    return nil;
}

static bool walk_step(uint64_t s) {
    NSString *n = [NSString stringWithFormat:@"%llu", s];
    if (stage[s] == WNone || stage[s] == WOver) return false;
    if (waited[s] && !storage_current(s)) return false;
    if (!storage_current(s)) {
        if (rand() % 2) say(s, @"scan", false); // a walk that lost its slot may still speak: nobody hears it
        stage[s] = WOver;
        observe(@"WalkStops", n);
        return true;
    }
    if (stage[s] <= WCount && rand() % 8 == 0) { say(s, @"error", true); stage[s] = WOver; observe(@"WalkFails", n); return true; }
    switch (stage[s]) {
        case WOpen: own(s); say(s, @"scan", false); stage[s] = WCount; observe(@"WalkFirst", n); break;
        case WCount:
            if (counts[s] == 3 && storage_shown_seq != s) { scan_of(s)->tree.dropped = true; stage[s] = WLeaving; observe(@"WalkUnwatched", n); }
            else { stage[s] = WSave; observe(@"WalkCounts", n); }
            break;
        case WLeaving:
            if (storage_shown_seq != s && rand() % 4) return false; // time for the person to come back
            chosen_again += storage_shown_seq == s;
            stage[s] = storage_abandon(s) ? WOver : WCount;
            if (stage[s] == WCount) scan_of(s)->tree.dropped = false;
            observe(@"WalkAbandons", n);
            break;
        case WSave: stage[s] = WSized; observe(@"WalkSaves", n); break;
        case WSized: say(s, @"sized", false); stage[s] = WMark; observe(@"WalkSized", n); break;
        case WMark: assert(storage_counted(s)); stage[s] = WQuiet; observe(@"WalkMarks", n); break;
        case WQuiet: say(s, @"done", true); stage[s] = WOver; observe(@"WalkDone", n); break;
        default: break;
    }
    return true;
}

static void record(const char *dir, unsigned seed) {
    srand(seed);
    for (int i = 0; i < 2; i++) storage_reset_locked(&storage_flights[i]);
    storage_kept_drop(@"/");
    storage_selected = NULL;
    storage_generation = 0;
    storage_shown_seq = 0;
    event = false;
    memset(stage, 0, sizeof(stage));
    memset(waited, 0, sizeof(waited));
    char path[PATH_MAX];
    snprintf(path, sizeof(path), "%s/run-%02u.jsonl", dir, seed);
    assert((trace = fopen(path, "wx")));
    observe(nil, nil);
    while (storage_generation < GENS) {
        int r = rand() % 20;
        if (r < 3) {
            int p = rand() % 2 ? 3 : rand() % 4;
            bool refresh = rand() % 5 == 0, resume = false, ready = false;
            uint64_t waits = storage_parked.scan ? (uint64_t)storage_parked.scan->seq : 0, last = storage_generation, seq = storage_select(paths[p], refresh, &resume, &ready);
            if (ready) switchblade_desktop_notify_host(1, SWITCHBLADE_MENU_STORAGE_READY);
            if (storage_parked.scan) waited[storage_parked.scan->seq] = true;
            if (refresh) storage_cache_invalidate_path(paths[p]); // as switchblade_mac_storage_scan
            if (resume && seq > last && waits && scan_of(seq)) { // the parked count goes on
                assert(counts[waits] == p && stage[waits] != WOver);
                stage[waits] = WNone;
                stage[seq] = WCount;
                counts[seq] = p;
                went_on++;
            }
            if (!resume) { stage[seq] = ready ? WMark : WOpen; counts[seq] = p; }
            answered += ready && seq == storage_generation && last < seq;
            observe(@"Asked", [NSString stringWithFormat:@"\"%@\",%s", names[p], refresh ? "true" : "false"]);
        } else if (r == 3 && rand() % 4 == 0) {
            (void)storage_next_seq();
            observe(@"Cancelled", nil);
        } else if (r == 4 && rand() % 3 == 0) {
            for (int i = 0; i < 2; i++) if (storage_flights[i].phase == StorageComplete) storage_flights[i].finished -= 1000;
            for (int i = 0; i < STORAGE_KEPT; i++) storage_kept[i].at -= 1000;
            storage_parked.at -= 1000;
            observe(@"Aged", nil);
        } else if (r < 8) {
            if (!event) continue;
            uint8_t buf[256];
            event = false;
            (void)storage_selected_read(buf, sizeof(buf));
            observe(@"Taken", nil);
        } else {
            uint64_t s = storage_generation - MIN(storage_generation, (uint64_t)(rand() % 6));
            if (s) walk_step(s);
        }
    }
    assert(fclose(trace) == 0);
}

// --- 2. replays ---------------------------------------------------------------------------------------------
static uint64_t scan(NSString *path) {
    const char *p = path.fileSystemRepresentation;
    return switchblade_mac_storage_scan(1, (const uint8_t *)p, strlen(p), 0);
}
static StorageFlight *flight(uint64_t seq) {
    for (int i = 0; i < 2; i++) if (storage_flights[i].seq == seq) return &storage_flights[i];
    return NULL;
}
static void until(bool (^done)(void)) {
    for (int i = 0; i < 5000 && !done(); i++) usleep(1000);
    assert(done());
}
static NSString *place(NSString *base, NSString *name) {
    NSString *path = [base stringByAppendingPathComponent:name];
    assert([NSFileManager.defaultManager createDirectoryAtPath:[path stringByAppendingPathComponent:@"in"] withIntermediateDirectories:YES attributes:nil error:nil]);
    assert([[NSMutableData dataWithLength:8192] writeToFile:[path stringByAppendingPathComponent:@"in/data"] atomically:NO]);
    return path;
}
static ino_t inode_of(NSString *path) {
    struct stat st;
    assert(lstat(path.fileSystemRepresentation, &st) == 0);
    return st.st_ino;
}
static NSString *shown_text(void) {
    pthread_mutex_lock(&storage_flights_mu);
    NSData *d = storage_selected ? storage_selected->latest : nil;
    pthread_mutex_unlock(&storage_flights_mu);
    return d ? [[NSString alloc] initWithData:d encoding:NSUTF8StringEncoding] : @"";
}

// break-alias: /usr is on the system volume, /System/Volumes/Data/usr is another folder on the data volume.
static void check_two_names(void) {
    struct stat a, b;
    assert(lstat("/usr", &a) == 0 && lstat("/System/Volumes/Data/usr", &b) == 0);
    assert(a.st_dev != b.st_dev || a.st_ino != b.st_ino);
    bool resume = false, ready = false;
    uint64_t first = storage_select(@"/usr", false, &resume, &ready);
    assert(first && !resume);
    uint64_t second = storage_select(@"/System/Volumes/Data/usr", false, &resume, &ready);
    assert(second != first && !resume);
    // One place written with a slash at its end is still one place.
    assert(storage_select(@"/usr/", false, &resume, &ready) == first && resume);
    storage_next_seq();
}

// break-keep: a place counted in the background shows its sizes at once after two other places were chosen,
// whether its tree could be saved or not. A rescan counts again.
static void check_unsaved(NSString *base, bool can_save) {
    NSString *store = [base stringByAppendingPathComponent:can_save ? @"store" : @"no-store"];
    if (can_save) assert(mkdir(store.fileSystemRepresentation, 0700) == 0);
    assert(setenv("SWITCHBLADE_HOME", store.fileSystemRepresentation, 1) == 0);
    NSString *wide = place(base, can_save ? @"wide1" : @"wide2"), *a = place(base, can_save ? @"a1" : @"a2"), *b = place(base, can_save ? @"b1" : @"b2");
    held_inode = inode_of(wide);
    ino_t inner = inode_of([wide stringByAppendingPathComponent:@"in"]);
    uint64_t first = scan(wide);
    until(^bool { return [shown_text() containsString:@"\tscan\t"]; });
    held_inode = inode_of(a);
    uint64_t second = scan(a); // the person goes on; the first place is counted in the background
    until(^bool { return flight(first) && flight(first)->phase == StorageComplete; });
    uint64_t third = scan(b);
    assert(second != first && third != second && !flight(first) && flight(second));
    held_inode = inner; // the new count cannot reach the file of 8,192 bytes yet
    uint64_t again = scan(wide);
    assert(again != first);
    usleep(300000);
    bool sizes = [[shown_text() componentsSeparatedByString:@"\t"][2] longLongValue] >= 8192;
    assert(sizes);
    assert(!storage_kept[0].root || ![storage_kept[0].root isEqualToString:wide]); // answered once
    const char *p = wide.fileSystemRepresentation;
    uint64_t rescan = switchblade_mac_storage_scan(1, (const uint8_t *)p, strlen(p), 1);
    usleep(100000);
    assert(rescan > again && [[shown_text() componentsSeparatedByString:@"\t"][2] longLongValue] < 8192);
    held_inode = 0;
    storage_next_seq();
    usleep(100000);
}

static NSData *line_of(uint64_t seq, const char *status, size_t bytes) {
    NSMutableData *d = [[[NSString stringWithFormat:@"%llu\t%s\t5\t1\t0\t9\t1\n", seq, status] dataUsingEncoding:NSUTF8StringEncoding] mutableCopy];
    if (d.length < bytes) d.length = bytes;
    return d;
}
static unsigned kept_count(void) {
    unsigned n = 0;
    while (n < STORAGE_KEPT && storage_kept[n].root) n++;
    return n;
}

// The kept screens: their limits, their time, their date, and what a change of a place takes with it.
static void check_kept(void) {
    CFAbsoluteTime now = CFAbsoluteTimeGetCurrent(), at = 0;
    storage_kept_drop(@"/");
    for (int i = 0; i < 20; i++) storage_kept_put_locked([NSString stringWithFormat:@"/k/%d", i], line_of(1, "done", 0), now);
    assert(kept_count() == STORAGE_KEPT && !storage_kept_take_locked(@"/k/11", 2, &at) && storage_kept_take_locked(@"/k/12", 2, &at));
    storage_kept_put_locked(@"/big", line_of(1, "done", STORAGE_KEPT_BYTES), now);
    assert(kept_count() == 1);
    storage_kept_put_locked(@"/bigger", line_of(1, "done", STORAGE_KEPT_BYTES + 1), now);
    storage_kept_put_locked(@"/old", line_of(1, "done", 0), now - 901);
    storage_kept_put_locked(@"/half", line_of(1, "scan", 0), now);
    storage_kept_put_locked(@"/failed", line_of(1, "error", 0), now);
    assert(kept_count() == 1);
    storage_kept_drop(@"/big/in");
    assert(kept_count() == 0);
    for (NSString *p in @[@"/System/Volumes/Data", @"/u", @"/u/a", @"/u/ab", @"/u/a/in"]) storage_kept_put_locked(p, line_of(1, "sized", 0), now - 60);
    storage_kept_drop(@"/u/a");
    assert(kept_count() == 1 && [storage_kept[0].root isEqualToString:@"/u/ab"]);
    NSString *s = [[NSString alloc] initWithData:storage_kept_take_locked(@"/u/ab", 77, &at) encoding:NSUTF8StringEncoding];
    NSString *want = [NSString stringWithFormat:@"77\tsized\t5\t1\t0\t9\t1\t0:0:0\t%lld\n", (long long)(now - 60 + kCFAbsoluteTimeIntervalSince1970)];
    assert([s isEqualToString:want] && at == now - 60 && kept_count() == 0);
}

// A first count that gave way goes on under a new number when its place is chosen again, and ends.
// storage_parked_mac_test.m compares its sizes.
static void check_gave_way(NSString *base) {
    NSString *home = place(base, @"h"), *deep = place(base, @"h2/x/y"), *third = place(base, @"t");
    held_inode = inode_of(deep);
    uint64_t second = scan(deep);
    until(^bool { return [shown_text() containsString:@"\tscan\t"]; });
    pthread_mutex_lock(&storage_flights_mu);
    StorageFlight *other = flight(second) == &storage_flights[0] ? &storage_flights[1] : &storage_flights[0];
    storage_reset_locked(other); // a wider place that is still counted, without a thread of its own
    other->seq = ++storage_generation; other->phase = StorageWalking; other->root = home;
    pthread_mutex_unlock(&storage_flights_mu);
    assert(scan(third) != second && !flight(second) && other->root == home);
    held_inode = 0;
    uint64_t again = scan(deep);
    assert(again != second);
    until(^bool { return [shown_text() hasPrefix:[NSString stringWithFormat:@"%llu\tdone\t", again]]; });
    storage_next_seq();
}

int main(void) {
    @autoreleasepool {
        const char *dir = getenv("CONFORM_TRACE_DIR");
        if (dir) {
            for (unsigned seed = 1; seed <= 20; seed++) @autoreleasepool { record(dir, seed); }
            assert(chosen_again > 0); // else no run shows the guard of storage_abandon
            assert(answered > 0); // else no run shows a kept screen
            assert(went_on > 0); // else no run shows a parked count
            printf("storage_lanes_trace_mac_test: 20 traces, a leaving walk was chosen again %d times, a kept screen answered %d times, a parked count went on %d times\n", chosen_again, answered, went_on);
            return 0;
        }
        NSString *base = [NSTemporaryDirectory() stringByAppendingPathComponent:NSUUID.UUID.UUIDString];
        assert([NSFileManager.defaultManager createDirectoryAtPath:base withIntermediateDirectories:YES attributes:@{NSFilePosixPermissions: @0700} error:nil]);
        check_two_names();
        check_kept();
        check_unsaved(base, true);
        check_unsaved(base, false);
        check_gave_way(base);
        assert([NSFileManager.defaultManager removeItemAtPath:base error:nil]);
        puts("storage_lanes_trace_mac_test: ok");
    }
    return 0;
}
