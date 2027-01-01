// Which walk may run when more places are asked for than there are walks, what
// the screen says before the first row, and how much of the Mac a walk takes.
// Made-up trees only. Built and run by scripts/test-storage.sh.
#import <Foundation/Foundation.h>
#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <sys/attr.h>
#include <sys/stat.h>
#include <unistd.h>
#include "switchblade_internal.h"
#include "switchblade_mac_util.h"

static pthread_mutex_t hook_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t hook_cv = PTHREAD_COND_INITIALIZER;
static ino_t held[4], order[4096];
static bool held_shared[4];
static int held_count, waiting, order_count;
static _Atomic int inside, most_inside, pause_us, slow_calls, fast_calls;

static int hook_bulk(int fd, struct attrlist *req, void *buf, size_t cap, uint64_t opts) {
    struct stat st;
    assert(fstat(fd, &st) == 0);
    bool shared = (req->forkattr & ATTR_CMNEXT_EXT_FLAGS) != 0;
    int now = atomic_fetch_add(&inside, 1) + 1, most = atomic_load(&most_inside);
    while (now > most && !atomic_compare_exchange_weak(&most_inside, &most, now)) {}
    atomic_fetch_add(qos_class_self() == QOS_CLASS_BACKGROUND ? &slow_calls : &fast_calls, 1);
    pthread_mutex_lock(&hook_mu);
    if (order_count < 4096) order[order_count++] = st.st_ino;
    for (;;) {
        bool stop = false;
        for (int i = 0; i < held_count; i++) stop |= held[i] == st.st_ino && held_shared[i] == shared;
        if (!stop) break;
        waiting++;
        pthread_cond_broadcast(&hook_cv);
        pthread_cond_wait(&hook_cv, &hook_mu);
        waiting--;
    }
    pthread_mutex_unlock(&hook_mu);
    if (pause_us) usleep((useconds_t)pause_us);
    int n = getattrlistbulk(fd, req, buf, cap, opts);
    atomic_fetch_sub(&inside, 1);
    return n;
}
#define STORAGE_INDEX_ROWS 64
#define getattrlistbulk(fd, req, buf, cap, opts) hook_bulk(fd, req, buf, cap, opts)
#include "storage_mac.m"
#undef getattrlistbulk

static dispatch_semaphore_t wake;
uint64_t switchblade_desktop_live_host(uint64_t host) { return host; }
void switchblade_desktop_notify_host(uint64_t host, int32_t code) {
    assert(host == 1 && code == SWITCHBLADE_MENU_STORAGE_READY);
    dispatch_semaphore_signal(wake);
}

static void hold(NSString *path, bool shared) {
    struct stat st;
    assert(lstat(path.fileSystemRepresentation, &st) == 0);
    pthread_mutex_lock(&hook_mu);
    held[held_count] = st.st_ino;
    held_shared[held_count++] = shared;
    pthread_mutex_unlock(&hook_mu);
}

static void wait_held(int n) {
    pthread_mutex_lock(&hook_mu);
    while (waiting < n) assert(pthread_cond_timedwait_relative_np(&hook_cv, &hook_mu, &(struct timespec){ .tv_sec = 5 }) == 0);
    pthread_mutex_unlock(&hook_mu);
}

static void let_go(void) {
    pthread_mutex_lock(&hook_mu);
    held_count = 0;
    pthread_cond_broadcast(&hook_cv);
    pthread_mutex_unlock(&hook_mu);
}

static uint64_t scan(NSString *path, bool refresh) {
    const char *p = path.fileSystemRepresentation;
    return switchblade_mac_storage_scan(1, (const uint8_t *)p, strlen(p), refresh);
}

// The next screen of `seq` in this state, or nil when none comes in time.
static NSString *screen(uint64_t seq, NSString *state) {
    static uint8_t bytes[512 * 1024];
    NSString *want = [NSString stringWithFormat:@"%llu\t%@\t", seq, state];
    while (!dispatch_semaphore_wait(wake, dispatch_time(DISPATCH_TIME_NOW, 20 * NSEC_PER_SEC))) {
        uint64_t len = switchblade_mac_storage_read(1, bytes, sizeof(bytes));
        NSString *s = [[NSString alloc] initWithBytes:bytes length:len encoding:NSUTF8StringEncoding];
        if ([s hasPrefix:want]) return s;
    }
    return nil;
}

static NSString *place(NSString *base, NSString *name) {
    NSString *path = [base stringByAppendingPathComponent:name];
    assert([NSFileManager.defaultManager createDirectoryAtPath:[path stringByAppendingPathComponent:@"in"] withIntermediateDirectories:YES attributes:nil error:nil]);
    assert([[NSMutableData dataWithLength:8192] writeToFile:[path stringByAppendingPathComponent:@"in/data"] atomically:NO]);
    return path;
}

// Home and one folder are still being counted. A third place, the disk or a
// folder deeper down, gets a walk at once; the widest place keeps its own.
static void check_third_place(NSString *base) {
    NSString *home = place(base, @"home"), *deep = place(base, @"home/one/two"), *third = place(base, @"third");
    hold(home, false);
    hold(deep, false);
    uint64_t first = scan(home, true), second = scan(deep, true);
    wait_held(2);
    assert(first && second && first != second);
    uint64_t seq = scan(third, false);
    assert(seq && seq != first && seq != second);
    assert([screen(seq, @"done") containsString:@"\tin\n"]);
    assert(scan(home, false) == first);
    let_go();
    assert([screen(first, @"done") containsString:@"\tin\n"]);
    storage_next_seq();
}

// The second pass of a counted place only adds what is shared. It gives way
// before a place that is still being counted, however deep that one is.
static void check_shared_pass_yields(NSString *base) {
    NSString *home = place(base, @"counted"), *deep = place(base, @"x/y/counting"), *third = place(base, @"asked");
    hold(home, true);
    uint64_t first = scan(home, true);
    assert(screen(first, @"sized"));
    wait_held(1);
    hold(deep, false);
    uint64_t second = scan(deep, true);
    wait_held(2);
    uint64_t seq = scan(third, false);
    assert(seq && screen(seq, @"done"));
    assert(scan(deep, false) == second);
    let_go();
    assert(screen(second, @"done"));
    storage_next_seq();
}

// Before anything is listed the screen has the free space and a running walk.
static void check_first_screen(NSString *base) {
    NSString *slow = place(base, @"slow");
    hold(slow, false);
    uint64_t seq = scan(slow, true);
    NSString *s = screen(seq, @"scan");
    assert(s && ![s containsString:@"row\t"]);
    assert([[s componentsSeparatedByString:@"\t"][5] longLongValue] > 0);
    let_go();
    assert(screen(seq, @"done"));
}

static NSString *wide_place(NSString *base, NSString *name, int tops, int subs) {
    NSString *path = [base stringByAppendingPathComponent:name];
    for (int i = 0; i < tops; i++)
        for (int j = 0; j < subs; j++)
            assert(([NSFileManager.defaultManager createDirectoryAtPath:[path stringByAppendingPathComponent:[NSString stringWithFormat:@"t%02d/s%02d/leaf", i, j]] withIntermediateDirectories:YES attributes:nil error:nil]));
    return path;
}

// Every folder of the place is opened before the walk goes deep into one, so
// that all rows stand on the screen while their sizes grow.
static void check_all_rows_early(NSString *base) {
    NSString *path = wide_place(base, @"wide", 24, 40);
    order_count = 0;
    uint64_t seq = scan(path, true);
    assert(screen(seq, @"done"));
    int last = -1, total = 24 * 81 + 1;
    for (int i = 0; i < 24; i++) {
        struct stat st;
        assert((lstat([path stringByAppendingPathComponent:[NSString stringWithFormat:@"t%02d", i]].fileSystemRepresentation, &st) == 0));
        for (int k = 0; k < order_count; k++) if (order[k] == st.st_ino) { if (k > last) last = k; break; }
    }
    if (last < 0 || last >= total / 3) { fprintf(stderr, "last row opened as folder %d of %d\n", last, total); abort(); }
}

// A closed panel, or the panel on another page, leaves one worker in the
// background. The walk that runs is at full speed again on return.
// A walk that nobody waits for and whose result is too big to save ends.
static void check_quiet(NSString *base) {
    NSString *path = wide_place(base, @"quiet", 24, 40), *other = place(base, @"other");
    for (int page = 0; page < 2; page++) {
        if (page) switchblade_mac_storage_watch(1, 0); else switchblade_storage_on_visible(false);
        most_inside = slow_calls = fast_calls = 0;
        pause_us = 0; // timers are late in the background
        assert(screen(scan(path, true), @"sized"));
        assert(most_inside == 1 && slow_calls > 0 && fast_calls == 0);
        pause_us = 200;
        uint64_t seq = scan(path, true);
        usleep(100000);
        most_inside = slow_calls = fast_calls = 0;
        if (page) switchblade_mac_storage_watch(1, 1); else switchblade_storage_on_visible(true);
        assert(screen(seq, @"sized"));
        assert(most_inside > 2 && fast_calls > slow_calls);
        storage_next_seq();
        usleep(50000); // its workers see it
    }
    pause_us = 4000;
    uint64_t left = scan(path, true);
    while (dispatch_semaphore_wait(wake, DISPATCH_TIME_NOW) == 0) {}
    usleep(400000); // more than 64 folders in: the tree is dropped
    assert(screen(scan(other, true), @"done"));
    for (int i = 0; i < 200 && storage_current(left); i++) usleep(5000);
    assert(!storage_current(left));
    pause_us = 0;
}

int main(void) {
    @autoreleasepool {
        wake = dispatch_semaphore_create(0);
        NSString *base = [NSTemporaryDirectory() stringByAppendingPathComponent:NSUUID.UUID.UUIDString];
        assert([NSFileManager.defaultManager createDirectoryAtPath:base withIntermediateDirectories:YES attributes:@{NSFilePosixPermissions: @0700} error:nil]);
        assert(setenv("SWITCHBLADE_HOME", base.fileSystemRepresentation, 1) == 0);
        const char *only = getenv("ONLY");
        struct { const char *name; void (*run)(NSString *); } checks[] = {
            { "third", check_third_place }, { "shared", check_shared_pass_yields }, { "first", check_first_screen },
            { "rows", check_all_rows_early }, { "quiet", check_quiet },
        };
        for (size_t i = 0; i < sizeof(checks) / sizeof(*checks); i++)
            if (!only || !strcmp(only, checks[i].name)) checks[i].run(base);
        storage_next_seq();
        assert([NSFileManager.defaultManager removeItemAtPath:base error:nil]);
        puts("storage_lanes_mac_test: ok");
    }
    return 0;
}
