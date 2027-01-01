// A first count that gives way goes on where it stopped: the same sizes as a
// count without a stop, every folder read once. Made-up trees only.
// Built and run by scripts/test-storage.sh. MEASURE=<folders> prints what one
// parked count costs in memory.
#import <Foundation/Foundation.h>
#include <assert.h>
#include <mach/mach.h>
#include <pthread.h>
#include <stdatomic.h>
#include <sys/attr.h>
#include <sys/clonefile.h>
#include <sys/stat.h>
#include <unistd.h>
#include "switchblade_internal.h"
#include "switchblade_mac_util.h"

enum { READS = 65536 };
static pthread_mutex_t hook_mu = PTHREAD_MUTEX_INITIALIZER;
static ino_t reads[READS];
static _Atomic ino_t slow_ino;
static _Atomic int read_count, pause_us;
static _Atomic bool held, save_held;
static _Atomic int saving;
static size_t park_limit = 512u * 1024 * 1024;

// Names every read folder, can hold one of them, and gives each entry called
// "firm" the flag of a firmlink, which no test can make.
static int hook_bulk(int fd, struct attrlist *req, uint8_t *buf, size_t cap, uint64_t opts) {
    struct stat st;
    assert(fstat(fd, &st) == 0);
    while (held && st.st_ino == slow_ino) usleep(500);
    if (pause_us) usleep((useconds_t)pause_us);
    int n = getattrlistbulk(fd, req, buf, cap, opts);
    if (n > 0) {
        pthread_mutex_lock(&hook_mu);
        if (read_count < READS) reads[read_count++] = st.st_ino;
        pthread_mutex_unlock(&hook_mu);
    }
    uint8_t *p = buf;
    for (int i = 0; i < n; i++) {
        uint32_t size;
        attribute_set_t got;
        attrreference_t name;
        memcpy(&size, p, 4);
        memcpy(&got, p + 4, sizeof(got));
        uint8_t *ref = p + 4 + sizeof(got) + (got.commonattr & ATTR_CMN_ERROR ? 4 : 0), *flags = ref + sizeof(name) + 8;
        memcpy(&name, ref, sizeof(name));
        if (!strcmp((char *)ref + name.attr_dataoffset, "firm")) {
            uint32_t f;
            memcpy(&f, flags, 4);
            f |= SF_FIRMLINK;
            memcpy(flags, &f, 4);
        }
        p += size;
    }
    return n;
}
static int hook_fsync(int fd) { // the finished tree is being saved
    saving++;
    while (save_held) usleep(500);
    return fsync(fd);
}
#define STORAGE_PARK_BYTES park_limit
#define fsync(fd) hook_fsync(fd)
#define getattrlistbulk(fd, req, buf, cap, opts) hook_bulk(fd, req, buf, cap, opts)
#include "storage_mac.m"
#undef getattrlistbulk
#undef fsync

uint64_t switchblade_desktop_live_host(uint64_t host) { return host; }
void switchblade_desktop_notify_host(uint64_t host, int32_t code) { assert(host == 1 && code == SWITCHBLADE_MENU_STORAGE_READY); }

static uint64_t scan(NSString *path, bool refresh) {
    const char *p = path.fileSystemRepresentation;
    return switchblade_mac_storage_scan(1, (const uint8_t *)p, strlen(p), refresh);
}
static NSString *shown(void) {
    pthread_mutex_lock(&storage_flights_mu);
    NSData *d = storage_selected ? storage_selected->latest : nil;
    pthread_mutex_unlock(&storage_flights_mu);
    return d ? [[NSString alloc] initWithData:d encoding:NSUTF8StringEncoding] : @"";
}
static void until(bool (^done)(void)) {
    for (int i = 0; i < 40000 && !done(); i++) usleep(500);
    assert(done());
}
// The finished screen of `seq` without its number, free space, date and shared amounts.
static NSString *sizes(uint64_t seq) {
    NSString *want = [NSString stringWithFormat:@"%llu\t", seq];
    until(^bool { NSString *s = shown(); return [s hasPrefix:want] && ([s containsString:@"\tdone\t"] || [s containsString:@"\terror\t"]); });
    NSMutableArray<NSString *> *out = [NSMutableArray array];
    for (NSString *line in [shown() componentsSeparatedByString:@"\n"]) {
        NSArray<NSString *> *f = [line componentsSeparatedByString:@"\t"];
        if (!out.count) [out addObject:[NSString stringWithFormat:@"%@ %@ %@ %@ %@", f[1], f[2], f[3], f[4], f[6]]];
        else [out addObject:[[f subarrayWithRange:NSMakeRange(0, MIN(f.count, 4u))] componentsJoinedByString:@" "]];
    }
    return [out componentsJoinedByString:@"\n"];
}
static uint64_t shown_bytes(void) {
    NSArray<NSString *> *f = [shown() componentsSeparatedByString:@"\t"];
    return f.count > 2 ? (uint64_t)f[2].longLongValue : 0;
}
static void folder(NSString *path) { assert([NSFileManager.defaultManager createDirectoryAtPath:path withIntermediateDirectories:YES attributes:nil error:nil]); }
static void file(NSString *path, size_t bytes) { assert([[NSMutableData dataWithLength:bytes] writeToFile:path atomically:NO]); }
static ino_t inode_of(NSString *path) {
    struct stat st;
    assert(lstat(path.fileSystemRepresentation, &st) == 0);
    return st.st_ino;
}

static NSString *other, *third;
// Two more places are chosen: the deeper one, `tree`, gives way.
static void give_way(NSString *tree, uint64_t seq) {
    slow_ino = inode_of(other);
    held = true;
    (void)scan(other, true);
    (void)scan(third, true);
    pthread_mutex_lock(&storage_flights_mu);
    bool parked = storage_parked.scan && [storage_parked.root isEqualToString:tree];
    pthread_mutex_unlock(&storage_flights_mu);
    assert(!storage_current(seq) && parked);
}
static void rested(void) {
    until(^bool { pthread_mutex_lock(&storage_flights_mu); bool r = storage_parked.scan && storage_parked.scan->resting; pthread_mutex_unlock(&storage_flights_mu); return r; });
}
static uint64_t start(NSString *tree, int folders) {
    read_count = 0;
    uint64_t seq = scan(tree, true);
    until(^bool { return read_count >= folders; });
    return seq;
}

// Hard links and copies that cross the folders, folders without permission, a firmlink, and depth.
static NSString *make_tree(NSString *base, NSString *name) {
    NSString *tree = [base stringByAppendingPathComponent:name], *one = [tree stringByAppendingPathComponent:@"one"];
    folder(tree);
    file(one, 40960);
    for (int i = 0; i < 12; i++) {
        for (int j = 0; j < 12; j++) {
            NSString *in = [tree stringByAppendingPathComponent:[NSString stringWithFormat:@"t%02d/s%02d/leaf/deep", i, j]];
            folder(in);
            file([in stringByAppendingPathComponent:@"own"], 4096 * (size_t)(1 + (i * 7 + j) % 5));
            NSString *up = in.stringByDeletingLastPathComponent;
            assert(link(one.fileSystemRepresentation, [up stringByAppendingPathComponent:@"link"].fileSystemRepresentation) == 0);
            assert(clonefile(one.fileSystemRepresentation, [up stringByAppendingPathComponent:@"copy"].fileSystemRepresentation, 0) == 0);
        }
        NSString *firm = [tree stringByAppendingPathComponent:[NSString stringWithFormat:@"t%02d/firm", i]];
        folder(firm);
        file([firm stringByAppendingPathComponent:@"elsewhere"], 65536);
        NSString *locked = [tree stringByAppendingPathComponent:[NSString stringWithFormat:@"t%02d/locked", i]];
        folder(locked);
        assert(chmod(locked.fileSystemRepresentation, 0) == 0);
    }
    return tree;
}

// Stopped after 1 to 400 folders, once or twice, and chosen again at once or later.
static void check_same_sizes(NSString *base) {
    NSString *tree = make_tree(base, @"a/b/tree");
    NSString *want = sizes(start(tree, 0));
    int whole = read_count;
    assert([want hasPrefix:@"done "] && [want componentsSeparatedByString:@" "][3].intValue == 12);
    int parked = 0, at_once = 0;
    srand(402);
    for (int round = 0; round < 30; round++) {
        pause_us = 100;
        uint64_t seq = start(tree, 1 + rand() % 380);
        for (int stop = 0; stop <= round % 2; stop++) {
            usleep((useconds_t)(rand() % 3000));
            if (!storage_current(seq) || [shown() containsString:@"\tsized\t"] || [shown() containsString:@"\tdone\t"]) break;
            uint64_t before = shown_bytes();
            slow_ino = inode_of(other);
            held = true;
            (void)scan(other, true);
            (void)scan(third, true);
            assert(!storage_current(seq));
            if (!storage_parked.scan) { held = false; break; } // it finished in the meantime
            parked++;
            if (rand() % 2) rested(); else { at_once++; usleep((useconds_t)(rand() % 400)); }
            uint64_t again = scan(tree, false);
            assert(again > seq && ![storage_parked.root isEqualToString:tree] && shown_bytes() >= before);
            held = false;
            seq = again;
        }
        held = false;
        pause_us = 0;
        NSString *got = sizes(scan(tree, false));
        if (![got isEqualToString:want]) { fprintf(stderr, "round %d\nwant %s\ngot %s\n", round, want.UTF8String, got.UTF8String); abort(); }
        storage_next_seq();
        storage_cache_invalidate_path(@"/");
    }
    pause_us = 0;
    assert(parked > 12 && at_once > 3);
    // The first count reads each folder once over both parts; the second pass is not counted here.
    pause_us = 200;
    uint64_t seq = start(tree, 100);
    give_way(tree, seq);
    rested();
    assert(storage_parked.scan->root_fd == -1 && storage_parked.scan->open_dirs == 0);
    int first = read_count;
    usleep(20000);
    seq = scan(tree, false);
    held = false;
    until(^bool { return ![shown() containsString:@"\tscan\t"]; });
    storage_next_seq();
    int twice = 0, seen = 0;
    assert(first < whole);
    NSDirectoryEnumerator *all = [NSFileManager.defaultManager enumeratorAtPath:tree];
    for (NSString *rel in all) {
        if (![all.fileAttributes[NSFileType] isEqual:NSFileTypeDirectory]) continue;
        ino_t ino = inode_of([tree stringByAppendingPathComponent:rel]);
        int n = 0;
        for (int i = 0; i < first; i++) n += reads[i] == ino;
        twice += n > 1;
        seen += n;
    }
    assert(twice == 0 && seen > 50);
    pause_us = 0;
    printf("parked %d times, %d of them chosen again at once\n", parked, at_once);
}

// Every folder is read and the sizes are being saved when the place gives way,
// then it is chosen again before or after its thread has left.
static void check_saving(NSString *base) {
    NSString *tree = make_tree(base, @"a/b/saving"), *want = sizes(start(tree, 0));
    for (int late = 0; late < 2; late++) {
        saving = 0;
        save_held = true;
        uint64_t seq = scan(tree, true);
        until(^bool { return saving > 0; });
        int all = read_count;
        give_way(tree, seq);
        if (late) { save_held = false; rested(); }
        seq = scan(tree, false);
        save_held = false;
        until(^bool { return ![shown() containsString:@"\tscan\t"]; });
        assert(shown_bytes() > 0 && saving >= 2);
        held = false;
        assert([sizes(seq) isEqualToString:want] && all > 0);
        // The saved tree answers the next choice with the same sizes.
        storage_next_seq();
        struct stat st;
        int fd = storage_open_root(tree.fileSystemRepresentation, storage_open_flags, &st);
        StorageListing *listing = storage_tree_read(st.st_dev, st.st_ino, fd, NULL, 0);
        close(fd);
        assert(listing && listing.branch.bytes == (uint64_t)[want componentsSeparatedByString:@" "][1].longLongValue);
        storage_cache_invalidate_path(@"/");
    }
}

// The tree changes where it was not read yet: one folder is gone, one is a link now, one is another folder,
// one has a new file. The sizes are those of a count made after the change.
static void check_changed(NSString *base) {
    NSString *tree = make_tree(base, @"a/b/changing");
    pause_us = 300;
    uint64_t seq = start(tree, 60);
    give_way(tree, seq);
    rested();
    NSFileManager *fm = NSFileManager.defaultManager;
    NSMutableArray<NSString *> *left = [NSMutableArray array];
    for (int l = 0; l < 2; l++)
        for (size_t i = 0; i < storage_parked.scan->queue[l].len; i++) {
            NSString *p = [tree stringByAppendingPathComponent:@(storage_parked.scan->queue[l].items[i].rel)];
            if (![p hasSuffix:@"locked"]) [left addObject:p];
        }
    assert(left.count >= 4);
    assert([fm removeItemAtPath:left[0] error:nil]);
    NSString *moved = [base stringByAppendingPathComponent:@"moved"];
    assert([fm moveItemAtPath:left[1] toPath:moved error:nil]);
    folder(left[1]);
    file([left[1] stringByAppendingPathComponent:@"new"], 12288);
    file([left[2] stringByAppendingPathComponent:@"added"], 20480);
    seq = scan(tree, false);
    held = false;
    NSString *got = sizes(seq);
    // The saved tree names the folder that is there, not the one that was.
    struct stat now;
    int fd = storage_open_root([left[1] fileSystemRepresentation], storage_open_flags, &now);
    assert(storage_tree_read(now.st_dev, now.st_ino, fd, NULL, 0));
    close(fd);
    NSString *want = sizes(scan(tree, true));
    if (![got isEqualToString:want]) { fprintf(stderr, "changed\nwant %s\ngot %s\n", want.UTF8String, got.UTF8String); abort(); }
    // The place itself is another folder now: it is counted from the start.
    seq = start(tree, 60);
    give_way(tree, seq);
    rested();
    assert([fm moveItemAtPath:tree toPath:[base stringByAppendingPathComponent:@"old-tree"] error:nil]);
    folder([tree stringByAppendingPathComponent:@"only"]);
    seq = scan(tree, false);
    held = false;
    assert([sizes(seq) hasPrefix:@"done 0 1 0 1"]);
    pause_us = 0;
    storage_next_seq();
}

// What ends a parked count, and what does not.
static void check_ends(NSString *base) {
    NSString *tree = make_tree(base, @"a/b/ending"), *second = make_tree(base, @"a/b/second");
    pause_us = 300;
    for (int why = 0; why < 8; why++) {
        park_limit = why == 7 ? 1000 : 512u * 1024 * 1024;
        uint64_t seq = start(tree, 40);
        give_way(tree, seq);
        __weak SBStorageScan *parked = storage_parked.scan;
        if (why % 2 && why < 7) rested();
        bool ends = true;
        if (why == 0) storage_cache_invalidate_path([tree stringByAppendingPathComponent:@"t01"]); // Trash, rescan in it
        else if (why == 1) storage_cache_invalidate_path(base); // around it
        else if (why == 2) (void)switchblade_mac_storage_scan(1, NULL, 0, 1); // Clear
        else if (why == 3) { storage_parked.at -= STORAGE_PARK_S; (void)scan(tree, false); }
        else if (why == 4) { (void)scan(tree, true); }
        else if (why == 5) { (void)scan(second, true); usleep(5000); (void)scan(third, true); (void)scan(other, false); assert([storage_parked.root isEqualToString:second]); }
        else if (why == 7) {} // too big to keep
        else { storage_cache_invalidate_path(third); (void)storage_next_seq(); ends = false; }
        if (ends) until(^bool { @autoreleasepool { return parked == nil; } });
        else assert(storage_parked.scan == parked && parked);
        held = false;
        storage_next_seq();
        storage_cache_invalidate_path(@"/");
        usleep(20000);
    }
    pause_us = 0;
}

static uint64_t footprint(void) {
    task_vm_info_data_t info;
    mach_msg_type_number_t n = TASK_VM_INFO_COUNT;
    assert(task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&info, &n) == KERN_SUCCESS);
    return info.phys_footprint;
}
static void measure(NSString *base, int folders) {
    NSString *tree = [base stringByAppendingPathComponent:@"a/b/big"];
    for (int i = 0; i < folders / 1000; i++) @autoreleasepool {
        NSString *top = [tree stringByAppendingPathComponent:[NSString stringWithFormat:@"group-%05d", i]];
        folder(top);
        for (int j = 0; j < 999; j++) {
            char p[PATH_MAX];
            snprintf(p, sizeof(p), "%s/folder-%05d", top.fileSystemRepresentation, j);
            assert(mkdir(p, 0700) == 0);
            strlcat(p, "/file", sizeof(p));
            int fd = open(p, O_CREAT | O_WRONLY, 0600);
            assert(fd >= 0 && write(fd, p, 64) == 64 && close(fd) == 0);
        }
    }
    uint64_t seq = scan(tree, true);
    until(^bool { pthread_mutex_lock(&storage_flights_mu); SBStorageScan *s = storage_flights[0].scan ?: storage_flights[1].scan; bool far = s && s->tree.len > (uint32_t)folders * 9 / 10; pthread_mutex_unlock(&storage_flights_mu); return far; });
    give_way(tree, seq);
    rested();
    usleep(300000);
    SBStorageScan *s = storage_parked.scan;
    size_t rows = s->tree.len, queued = storage_queued(s), keys = 0, slots = 0;
    for (int i = 0; i < STORAGE_LINK_SHARDS; i++) { keys += s->links->shards[i].len; slots += s->links->shards[i].cap; }
    size_t bytes = storage_scan_bytes(s);
    s = nil;
    uint64_t with = footprint();
    storage_cache_invalidate_path(@"/");
    usleep(500000);
    uint64_t without = footprint();
    printf("parked at %zu folders, %zu queued, %zu file keys in %zu slots: %.1f MB by sum, footprint falls by %.1f MB, %.0f bytes a folder (keys %.0f)\n",
        rows, queued, keys, slots, (double)bytes / 1e6, (double)(with - without) / 1e6, (double)(with - without) / (double)rows, (double)slots * 8 / (double)rows);
    held = false;
}

static void unlock(NSString *base) {
    NSDirectoryEnumerator *all = [NSFileManager.defaultManager enumeratorAtPath:base];
    for (NSString *rel in all) if ([rel hasSuffix:@"locked"]) (void)chmod([base stringByAppendingPathComponent:rel].fileSystemRepresentation, 0700);
}

int main(void) {
    @autoreleasepool {
        NSString *base = [NSTemporaryDirectory() stringByAppendingPathComponent:NSUUID.UUID.UUIDString];
        folder(base);
        NSString *store = [base stringByAppendingPathComponent:@"store"];
        folder(store);
        assert(setenv("SWITCHBLADE_HOME", store.fileSystemRepresentation, 1) == 0);
        other = [base stringByAppendingPathComponent:@"other"];
        third = [base stringByAppendingPathComponent:@"third"];
        folder(other);
        folder(third);
        file([other stringByAppendingPathComponent:@"x"], 1);
        const char *folders = getenv("MEASURE");
        if (folders) measure(base, atoi(folders));
        else {
            check_same_sizes(base);
            check_saving(base);
            check_changed(base);
            check_ends(base);
        }
        storage_next_seq();
        usleep(100000);
        unlock(base);
        assert([NSFileManager.defaultManager removeItemAtPath:base error:nil]);
        puts("storage_parked_mac_test: ok");
    }
    return 0;
}
