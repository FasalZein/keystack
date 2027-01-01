// End-to-end macOS Storage walk regression test for SF_DATALESS folders,
// EDEADLK errors, and per-thread dataless materialization policy.
//
// Run on macOS:
//   xcrun clang -std=c23 -fobjc-arc -O2 -Wall -Wextra -Werror \
//     -Ilibs/switchblade_host/mac -Ilibs/ui/mac -framework Cocoa \
//     tests/storage_dataless_mac_test.m -o /tmp/sb_storage_dataless_test && /tmp/sb_storage_dataless_test

#import <Foundation/Foundation.h>
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <libproc.h>
#include <sys/proc_info.h>
#include <stdatomic.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/attr.h>
#include <sys/clonefile.h>
#include <sys/mount.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/vnode.h>
#include <unistd.h>
#include "storage_cleanup.h"
#include "switchblade_internal.h"
#include "switchblade_mac_util.h"

static _Atomic bool hook_active;
static _Atomic bool hook_root_dataless;
static _Atomic bool hook_force_plain_root;
static _Atomic int hook_root_open_calls;
static _Atomic int hook_cloud_openat_calls;
static _Atomic int hook_path_opens;
static _Atomic int hook_policy_violations;
static _Atomic int hook_bulk_calls;
static _Atomic int hook_helper_calls;
static _Atomic bool hook_wait_second_worker;
static pthread_mutex_t hook_threads_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_t hook_threads[16];
static int hook_thread_count;
static dispatch_semaphore_t hook_second_sem;
static ino_t hook_root_ino;
static ino_t hook_deadlk_list_ino;
static _Atomic uint64_t hook_blocked_ino;
static dispatch_semaphore_t hook_entered, hook_release;
static _Atomic uint64_t hook_plain_ino;
static _Atomic blkcnt_t hook_alice_blocks;
static _Atomic uint64_t hook_vanish_trigger_ino;
static char hook_vanish_src[PATH_MAX], hook_vanish_dst[PATH_MAX];
static pthread_t hook_main_thread;

static int hook_lstat(const char *path, struct stat *st) {
    int rc = lstat(path, st);
    if (rc == 0 && atomic_load(&hook_active) && atomic_load(&hook_root_dataless))
        st->st_flags |= SF_DATALESS;
    return rc;
}

static int hook_open(const char *path, int flags) {
    if (atomic_load(&hook_active)) atomic_fetch_add(&hook_root_open_calls, 1);
    return open(path, flags);
}

static int hook_openat(int fd, const char *name, int flags, ...) {
    if (flags & O_CREAT) {
        va_list args;
        va_start(args, flags);
        int mode = va_arg(args, int);
        va_end(args);
        return openat(fd, name, flags, mode);
    }
    if (flags & O_NOFOLLOW_ANY) atomic_fetch_add(&hook_path_opens, 1);
    if (atomic_load(&hook_active)) {
        if (!strcmp(name, "cloud_dir")) {
            atomic_fetch_add(&hook_cloud_openat_calls, 1);
            errno = EIO;
            return -1;
        }
        if (!strcmp(name, "deadlk_open")) {
            errno = EDEADLK;
            return -1;
        }
    }
    return openat(fd, name, flags);
}

static int hook_fstatat(int fd, const char *name, struct stat *st, int flags) {
    int rc = fstatat(fd, name, st, flags);
    if (rc == 0 && atomic_load(&hook_active) &&
        (!strcmp(name, "cloud_dir") || !strcmp(name, "cloud_file"))) {
        st->st_flags |= SF_DATALESS;
    }
    blkcnt_t ab = atomic_load(&hook_alice_blocks);
    if (rc == 0 && ab > 0 && !strcmp(name, "alice")) st->st_blocks = ab;
    return rc;
}

static int hook_getattrlistbulk(int fd, void *req, void *buf, size_t cap, uint64_t opts) {
    if (atomic_load(&hook_active)) {
        int pol = getiopolicy_np(IOPOL_TYPE_VFS_MATERIALIZE_DATALESS_FILES, IOPOL_SCOPE_THREAD);
        if (pol != IOPOL_MATERIALIZE_DATALESS_FILES_OFF)
            atomic_fetch_add(&hook_policy_violations, 1);
        atomic_fetch_add(&hook_bulk_calls, 1);
        if (!pthread_equal(pthread_self(), hook_main_thread))
            atomic_fetch_add(&hook_helper_calls, 1);
        pthread_mutex_lock(&hook_threads_mu);
        bool seen_t = false;
        for (int i = 0; i < hook_thread_count; i++)
            if (pthread_equal(hook_threads[i], pthread_self())) { seen_t = true; break; }
        if (!seen_t && hook_thread_count < 16) hook_threads[hook_thread_count++] = pthread_self();
        int nthreads = hook_thread_count;
        pthread_mutex_unlock(&hook_threads_mu);
        struct stat st;
        if (fstat(fd, &st) == 0) {
            if (atomic_load(&hook_force_plain_root) && st.st_ino == hook_root_ino) {
                errno = ENOTSUP;
                return -1;
            }
            if (st.st_ino != hook_root_ino && hook_second_sem) {
                if (nthreads >= 2) dispatch_semaphore_signal(hook_second_sem);
                else if (atomic_exchange(&hook_wait_second_worker, false))
                    (void)dispatch_semaphore_wait(hook_second_sem, dispatch_time(DISPATCH_TIME_NOW, 2 * NSEC_PER_SEC));
            }
            if (hook_deadlk_list_ino && st.st_ino == hook_deadlk_list_ino) {
                errno = EDEADLK;
                return -1;
            }
        }
    }
    uint64_t blocked = atomic_load(&hook_blocked_ino);
    if (blocked) {
        struct stat current;
        if (!fstat(fd, &current) && current.st_ino == blocked && atomic_exchange(&hook_blocked_ino, 0)) {
            dispatch_semaphore_signal(hook_entered);
            assert(!dispatch_semaphore_wait(hook_release, dispatch_time(DISPATCH_TIME_NOW, 10 * NSEC_PER_SEC)));
        }
    }
    uint64_t pino = atomic_load(&hook_plain_ino);
    uint64_t vino = atomic_load(&hook_vanish_trigger_ino);
    if (pino || vino) {
        struct stat vst;
        if (fstat(fd, &vst) == 0) {
            if (vino && (uint64_t)vst.st_ino == vino &&
                atomic_exchange(&hook_vanish_trigger_ino, 0) == vino) {
                (void)rename(hook_vanish_src, hook_vanish_dst);
            }
            if (pino && (uint64_t)vst.st_ino == pino) {
                errno = ENOTSUP;
                return -1;
            }
        }
    }
    return getattrlistbulk(fd, req, buf, cap, opts);
}

static CFAbsoluteTime frozen_now;
static CFAbsoluteTime test_now(void) { return frozen_now ?: CFAbsoluteTimeGetCurrent(); }
static _Atomic unsigned body_reads;
static ssize_t hook_read(int fd, void *buf, size_t n) {
    if (n > 80) body_reads++;
    return read(fd, buf, n);
}
#define read hook_read
#define CFAbsoluteTimeGetCurrent test_now
#define lstat hook_lstat
#define open hook_open
#define openat hook_openat
#define fstatat hook_fstatat
#define getattrlistbulk hook_getattrlistbulk
#include "storage_mac.m"
#undef read
#undef CFAbsoluteTimeGetCurrent
#undef lstat
#undef open
#undef openat
#undef fstatat
#undef getattrlistbulk

static dispatch_semaphore_t wake;
static _Atomic unsigned frames;
static NSMutableArray<NSString *> *screens;
uint64_t switchblade_desktop_live_host(uint64_t host) { return host; }
void switchblade_desktop_notify_host(uint64_t host, int32_t code) {
    assert(host == 1 && code == SWITCHBLADE_MENU_STORAGE_READY);
    frames++;
    pthread_mutex_lock(&storage_flights_mu);
    NSData *latest = storage_selected ? storage_selected->latest : nil;
    pthread_mutex_unlock(&storage_flights_mu);
    if (latest && screens)
        [screens addObject:[[NSString alloc] initWithData:latest encoding:NSUTF8StringEncoding]];
    dispatch_semaphore_signal(wake);
}

static NSString *wait_result(uint64_t seq) {
    static uint8_t bytes[512 * 1024];
    for (;;) {
        assert(!dispatch_semaphore_wait(wake, dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC)));
        uint64_t len = switchblade_mac_storage_read(1, bytes, sizeof(bytes));
        NSString *s = [[NSString alloc] initWithBytes:bytes length:len encoding:NSUTF8StringEncoding];
        if ([s hasPrefix:[NSString stringWithFormat:@"%llu\tdone\t", seq]] ||
            [s hasPrefix:[NSString stringWithFormat:@"%llu\terror\t", seq]]) return s;
    }
}

static uint64_t storage_test_rss(void) {
    struct proc_taskinfo info;
    assert(proc_pidinfo(getpid(), PROC_PIDTASKINFO, 0, &info, sizeof(info)) == sizeof(info));
    return info.pti_resident_size;
}

// Exercise the real scan owner, not a free counter: libmalloc can retain
// released buffers. Keep a wide margin for incidental framework allocations.
static void check_index_residency(void) {
    const uint32_t rows = 1024 * 1024;
    uint64_t before = storage_test_rss();
    @autoreleasepool {
        SBStorageScan *scan = [SBStorageScan new];
        for (uint32_t i = 0; i < rows; i++)
            assert(storage_branch_begin(&scan->tree, i + 1, 0, 0) == i);
        storage_tree_finish(&scan->tree);
        assert(scan->tree.rows[0].count == rows - 1);
    }
    assert(storage_test_rss() < before + rows * sizeof(StorageBranch) / 2);
}

static int open_fd_count(void) {
    int n = 0;
    for (int fd = 0; fd < 4096; fd++) n += fcntl(fd, F_GETFD) != -1;
    return n;
}

static NSString *wide_total(NSString *wide, int *path_opens) {
    atomic_store(&hook_path_opens, 0);
    uint64_t seq = storage_next_seq();
    storage_walk(1, seq, wide, true);
    NSString *header = [wait_result(seq) componentsSeparatedByString:@"\n"].firstObject;
    assert([header containsString:@"\tdone\t"]);
    *path_opens = atomic_load(&hook_path_opens);
    NSArray<NSString *> *f = [header componentsSeparatedByString:@"\t"];
    return [NSString stringWithFormat:@"%@ %@ %@", f[2], f[3], f[4]];
}

// Queued folders are opened from their parent, never again by path, within a
// budget from the process limit; past it (a tiny limit) they open by path.
static void check_parent_opens(NSString *base) {
    NSFileManager *fm = NSFileManager.defaultManager;
    NSString *wide = [base stringByAppendingPathComponent:@"wide"];
    NSData *payload = [NSMutableData dataWithLength:8192];
    for (int i = 0; i < 24; i++)
        for (int j = 0; j < 4; j++) {
            NSString *sub = [wide stringByAppendingPathComponent:[NSString stringWithFormat:@"w%d/x%d", i, j]];
            assert([fm createDirectoryAtPath:sub withIntermediateDirectories:YES attributes:nil error:nil]);
            assert([payload writeToFile:[sub stringByAppendingPathComponent:@"data"] atomically:NO]);
        }
    int fds = open_fd_count(), opens = 0;
    NSString *roomy = wide_total(wide, &opens);
    assert(opens == 0);
    assert(open_fd_count() == fds);
    struct rlimit orig, tiny;
    assert(getrlimit(RLIMIT_NOFILE, &orig) == 0);
    tiny = orig;
    tiny.rlim_cur = 72;
    assert(setrlimit(RLIMIT_NOFILE, &tiny) == 0);
    assert(storage_dir_budget(storage_worker_limit()) == 0);
    NSString *tight = wide_total(wide, &opens);
    assert(setrlimit(RLIMIT_NOFILE, &orig) == 0);
    assert(opens > 0 && [tight isEqualToString:roomy]);
    assert(open_fd_count() == fds);
}

static NSString *screen_head(NSString *status) {
    for (NSString *s in screens)
        if ([[s componentsSeparatedByString:@"\t"][1] isEqualToString:status]) return [s componentsSeparatedByString:@"\n"][0];
    return nil;
}

// The walk sizes a place without extent flags: its screen says the shared
// amount is not known yet ("-"), then a quiet second pass fills it in, both
// after a fresh walk and after a saved place is shown again.
static void check_shared_pass(NSString *base) {
    NSString *place = [base stringByAppendingPathComponent:@"pass"];
    NSString *inner = [place stringByAppendingPathComponent:@"in"];
    assert([NSFileManager.defaultManager createDirectoryAtPath:inner withIntermediateDirectories:YES attributes:nil error:nil]);
    NSString *file = [inner stringByAppendingPathComponent:@"big"];
    assert([[NSMutableData dataWithLength:1 << 20] writeToFile:file atomically:NO]);
    NSString *twin = [base stringByAppendingPathComponent:@"twin"];
    if (clonefile(file.fileSystemRepresentation, twin.fileSystemRepresentation, 0) != 0) { puts("SKIP shared pass: no clones"); return; }
    struct stat st;
    assert(lstat(file.fileSystemRepresentation, &st) == 0);
    NSString *want = [NSString stringWithFormat:@"\t%llu", (unsigned long long)st.st_blocks * 512];
    for (int refresh = 1; refresh >= 0; refresh--) {
        screens = [NSMutableArray array];
        uint64_t seq = storage_next_seq();
        storage_walk(1, seq, place, refresh);
        NSString *done = [wait_result(seq) componentsSeparatedByString:@"\n"][0];
        NSString *sized = screen_head(@"sized");
        assert(sized && [sized hasSuffix:@"\t-"]);
        assert([done containsString:@"\tdone\t"] && [done hasSuffix:want]);
        assert([[sized componentsSeparatedByString:@"\t"][2] isEqualToString:[done componentsSeparatedByString:@"\t"][2]]);
        screens = nil;
    }
}

int main(void) {
    @autoreleasepool {
        wake = dispatch_semaphore_create(0);
        check_index_residency();
        NSFileManager *fm = NSFileManager.defaultManager;
        NSString *base = [NSTemporaryDirectory() stringByAppendingPathComponent:NSUUID.UUID.UUIDString];
        assert(setenv("SWITCHBLADE_HOME", base.fileSystemRepresentation, 1) == 0);
        NSString *root = [base stringByAppendingPathComponent:@"root"];
        NSString *clean = [base stringByAppendingPathComponent:@"clean"];
        assert([fm createDirectoryAtPath:root withIntermediateDirectories:YES attributes:nil error:nil]);
        assert([fm createDirectoryAtPath:clean withIntermediateDirectories:YES attributes:nil error:nil]);
        assert([fm createDirectoryAtPath:[root stringByAppendingPathComponent:@"cloud_dir"] withIntermediateDirectories:YES attributes:nil error:nil]);
        assert([fm createDirectoryAtPath:[root stringByAppendingPathComponent:@"deadlk_open"] withIntermediateDirectories:YES attributes:nil error:nil]);
        NSString *deadlk_list = [root stringByAppendingPathComponent:@"deadlk_list"];
        assert([fm createDirectoryAtPath:deadlk_list withIntermediateDirectories:YES attributes:nil error:nil]);
        assert([fm createFileAtPath:[root stringByAppendingPathComponent:@"cloud_file"] contents:nil attributes:nil]);
        NSData *payload = [NSMutableData dataWithLength:4096];
        for (int i = 0; i < 8; i++) {
            NSString *sub = [root stringByAppendingPathComponent:[NSString stringWithFormat:@"sub%d", i]];
            assert([fm createDirectoryAtPath:sub withIntermediateDirectories:YES attributes:nil error:nil]);
            assert([payload writeToFile:[sub stringByAppendingPathComponent:@"data"] atomically:NO]);
        }
        assert([payload writeToFile:[clean stringByAppendingPathComponent:@"ok"] atomically:NO]);

        struct stat st;
        assert(lstat(root.fileSystemRepresentation, &st) == 0);
        hook_root_ino = st.st_ino;
        assert(lstat(deadlk_list.fileSystemRepresentation, &st) == 0);
        hook_deadlk_list_ino = st.st_ino;

        int proc_before = getiopolicy_np(IOPOL_TYPE_VFS_MATERIALIZE_DATALESS_FILES, IOPOL_SCOPE_PROCESS);
        int orig_thread = getiopolicy_np(IOPOL_TYPE_VFS_MATERIALIZE_DATALESS_FILES, IOPOL_SCOPE_THREAD);
        assert(proc_before >= 0 && orig_thread >= 0);
        assert(setiopolicy_np(IOPOL_TYPE_VFS_MATERIALIZE_DATALESS_FILES, IOPOL_SCOPE_THREAD,
                              IOPOL_MATERIALIZE_DATALESS_FILES_ON) == 0);
        hook_main_thread = pthread_self();

        // 1. Dataless scan root exits before open(), reports 0:1:0 error, and restores thread policy.
        atomic_store(&hook_root_open_calls, 0);
        atomic_store(&hook_root_dataless, true);
        atomic_store(&hook_active, true);
        uint64_t seq = storage_next_seq();
        storage_walk(1, seq, root, false);
        NSString *res = wait_result(seq);
        assert([res containsString:@"\terror\t"] && [res hasSuffix:@"\t0:1:0\n"]);
        assert(atomic_load(&hook_root_open_calls) == 0);
        assert(getiopolicy_np(IOPOL_TYPE_VFS_MATERIALIZE_DATALESS_FILES, IOPOL_SCOPE_THREAD) ==
               IOPOL_MATERIALIZE_DATALESS_FILES_ON);
        assert(getiopolicy_np(IOPOL_TYPE_VFS_MATERIALIZE_DATALESS_FILES, IOPOL_SCOPE_PROCESS) == proc_before);

        // 2. Mixed tree: SF_DATALESS folder skipped before openat(), EDEADLK on openat and
        //    getattrlistbulk both counted as unreadable, SF_DATALESS file kept at 0 bytes,
        //    and every scan thread (main and GCD helpers) runs with materialization OFF.
        atomic_store(&hook_root_dataless, false);
        atomic_store(&hook_force_plain_root, true);
        atomic_store(&hook_cloud_openat_calls, 0);
        atomic_store(&hook_policy_violations, 0);
        atomic_store(&hook_bulk_calls, 0);
        atomic_store(&hook_helper_calls, 0);
        hook_second_sem = dispatch_semaphore_create(0);
        pthread_mutex_lock(&hook_threads_mu);
        hook_thread_count = 0;
        pthread_mutex_unlock(&hook_threads_mu);
        atomic_store(&hook_wait_second_worker, true);
        seq = storage_next_seq();
        storage_walk(1, seq, root, false);
        res = wait_result(seq);
        NSString *header = [res componentsSeparatedByString:@"\n"].firstObject;
        assert([header containsString:@"\tdone\t"] && [header hasSuffix:@"\t0:3:0"]);
        assert(atomic_load(&hook_cloud_openat_calls) == 0);
        assert(atomic_load(&hook_policy_violations) == 0);
        assert(atomic_load(&hook_bulk_calls) > 1);
        assert(atomic_load(&hook_helper_calls) > 0);
        pthread_mutex_lock(&hook_threads_mu);
        assert(hook_thread_count >= 2);
        pthread_mutex_unlock(&hook_threads_mu);
        hook_second_sem = nil;
        assert(![res containsString:@"\tcloud_dir\n"]);
        assert([res containsString:@"row\t0\t0\tcloud_file\n"]);
        assert([res containsString:@"\tsub0\n"]);
        assert(getiopolicy_np(IOPOL_TYPE_VFS_MATERIALIZE_DATALESS_FILES, IOPOL_SCOPE_THREAD) ==
               IOPOL_MATERIALIZE_DATALESS_FILES_ON);
        assert(getiopolicy_np(IOPOL_TYPE_VFS_MATERIALIZE_DATALESS_FILES, IOPOL_SCOPE_PROCESS) == proc_before);

        // 3. Subsequent queued scan on switchblade.storage finishes cleanly after a dataless scan.
        const char *rp = root.fileSystemRepresentation;
        seq = switchblade_mac_storage_scan(1, (const uint8_t *)rp, strlen(rp), 0);
        res = wait_result(seq);
        header = [res componentsSeparatedByString:@"\n"].firstObject;
        assert([header containsString:@"\tdone\t"] && [header hasSuffix:@"\t0:3:0"]);
        assert(atomic_load(&hook_policy_violations) == 0);

        atomic_store(&hook_active, false);
        const char *cp = clean.fileSystemRepresentation;
        seq = switchblade_mac_storage_scan(1, (const uint8_t *)cp, strlen(cp), 0);
        res = wait_result(seq);
        assert([res containsString:@"\tdone\t"] && [res containsString:@"\tok\n"]);
        assert(getiopolicy_np(IOPOL_TYPE_VFS_MATERIALIZE_DATALESS_FILES, IOPOL_SCOPE_PROCESS) == proc_before);

        assert(setiopolicy_np(IOPOL_TYPE_VFS_MATERIALIZE_DATALESS_FILES, IOPOL_SCOPE_THREAD, orig_thread) == 0);
        // 4. Sharded inode set handles inode 0, duplicates, and multi-shard resizing;
        //    storage_open_rel rejects intermediate and final symlinks.
        StorageInodeSet *set = storage_links_create();
        assert(set != NULL);
        assert(storage_links_insert(NULL, 1) == STORAGE_LINK_OOM);
        assert(storage_links_insert(set, 0) == STORAGE_LINK_NEW && storage_links_insert(set, 0) == STORAGE_LINK_DUP);
        for (uint64_t i = 1; i <= 10000; i++) assert(storage_links_insert(set, i * 17) == STORAGE_LINK_NEW);
        for (uint64_t i = 1; i <= 10000; i++) assert(storage_links_insert(set, i * 17) == STORAGE_LINK_DUP);
        storage_links_destroy(set);
        NSString *sym = [clean stringByAppendingPathComponent:@"link"];
        assert(symlink(root.fileSystemRepresentation, sym.fileSystemRepresentation) == 0);
        int cfd = open(clean.fileSystemRepresentation, storage_open_flags);
        assert(cfd >= 0);
        assert(storage_open_rel(cfd, "link", 4) < 0 && (errno == ELOOP || errno == ENOTDIR));
        assert(storage_open_rel(cfd, "link/sub0", 9) < 0 && (errno == ELOOP || errno == ENOTDIR));
        close(cfd);

        // 5. Native splice cache: TTL, clock skew, different-device refusal, firmlink
        //    normalization, trash-style path invalidation, and non-zero leaf->bytes splice.
        storage_cache_invalidate_path(@"/");
        NSString *sp_disk = [base stringByAppendingPathComponent:@"sp_disk"];
        NSString *sp_home = [sp_disk stringByAppendingPathComponent:@"Users/alice"];
        assert([fm createDirectoryAtPath:sp_home withIntermediateDirectories:YES attributes:nil error:nil]);
        struct stat st_disk, st_home;
        int sp_fd = storage_open_root(sp_disk.fileSystemRepresentation, storage_open_flags, &st_disk);
        int sh_fd = storage_open_root(sp_home.fileSystemRepresentation, storage_open_flags, &st_home);
        assert(sp_fd >= 0 && sh_fd >= 0);
        close(sh_fd);

        CFAbsoluteTime t0 = 100000.0;
        StorageSplice out = {0};
        uint64_t *inos = NULL; size_t ic = 0; bool hz = false;
        // Different device is refused.
        StorageSplice wrong_dev = { .device = st_disk.st_dev + 1, .inode = (uint64_t)st_home.st_ino, .total = 500, .count = 3, .at = t0 };
        storage_cache_put(sp_home, wrong_dev, NULL, 0, false, t0, nil);
        assert(!storage_cache_lookup(sp_disk, sp_fd, st_disk.st_dev, t0, &out, &inos, &ic, &hz));

        // Matching (dev, ino) stored under /System/Volumes/Data alias hits, propagates skips,
        // and respects TTL and backward clock skew.
        uint64_t *seed = malloc(sizeof(uint64_t));
        assert(seed != NULL);
        seed[0] = 777777ULL;
        StorageSplice good = { .device = st_home.st_dev, .inode = (uint64_t)st_home.st_ino,
            .total = 500, .count = 3, .skipped = 2, .denied = 1, .unreadable = 1, .deep = 0, .at = t0 };
        NSString *alias_home = [@"/System/Volumes/Data" stringByAppendingString:sp_home];
        storage_cache_put(alias_home, good, seed, 1, false, t0, nil);
        assert(storage_cache_lookup(sp_disk, sp_fd, st_disk.st_dev, t0 + STORAGE_SPLICE_TTL_S - 1.0, &out, &inos, &ic, &hz));
        assert(out.total == 500 && out.count == 3 && out.skipped == 2 && ic == 1 && inos[0] == 777777ULL);
        free(inos); inos = NULL;
        assert(!storage_cache_lookup(sp_disk, sp_fd, st_disk.st_dev, t0 + STORAGE_SPLICE_TTL_S, &out, &inos, &ic, &hz));
        storage_cache_put(sp_home, good, NULL, 0, false, t0, nil);
        assert(!storage_cache_lookup(sp_disk, sp_fd, st_disk.st_dev, t0 - 1.0, &out, &inos, &ic, &hz));

        // Superseded scan cannot repopulate after invalidation.
        storage_cache_put(sp_home, good, NULL, 0, false, t0, ^bool{ return false; });
        assert(!storage_cache_lookup(sp_disk, sp_fd, st_disk.st_dev, t0, &out, &inos, &ic, &hz));

        // Sibling invalidation preserves sp_home; descendant invalidation evicts it.
        storage_cache_put(sp_home, good, NULL, 0, false, t0, nil);
        storage_cache_invalidate_path([sp_disk stringByAppendingPathComponent:@"Users/alice2/file"]);
        assert(storage_cache_lookup(sp_disk, sp_fd, st_disk.st_dev, t0, &out, &inos, &ic, &hz));
        free(inos); inos = NULL;
        storage_cache_invalidate_path([alias_home stringByAppendingPathComponent:@"Downloads/old"]);
        assert(!storage_cache_lookup(sp_disk, sp_fd, st_disk.st_dev, t0, &out, &inos, &ic, &hz));

        // Root eligibility and trailing-slash normalization on /System/Volumes/Data/.
        assert(!storage_cache_eligible(@"/") && !storage_cache_eligible(@"/System/Volumes/Data"));
        assert(!storage_cache_eligible(@"/System/Volumes/Data/"));
        assert([[storage_local_path_ns(@"/System/Volumes/Data/") description] isEqualToString:@"/System/Volumes/Data"]);

        // Trash-mask invalidation evicts only records with a '1' bit.
        storage_cache_put(sp_home, good, NULL, 0, false, t0, nil);
        NSString *rec = [NSString stringWithFormat:@"1\t2\t0\t%@/Downloads/x", sp_home];
        storage_cache_invalidate_trash(@[rec], @"0");
        assert(storage_cache_lookup(sp_disk, sp_fd, st_disk.st_dev, t0, &out, &inos, &ic, &hz));
        free(inos); inos = NULL;
        storage_cache_invalidate_trash(@[rec], @"1");
        assert(!storage_cache_lookup(sp_disk, sp_fd, st_disk.st_dev, t0, &out, &inos, &ic, &hz));

        // Skip-count propagation and 1 + count / non-zero leaf->bytes + total during an actual walk.
        struct stat st_users;
        assert(lstat([sp_disk stringByAppendingPathComponent:@"Users"].fileSystemRepresentation, &st_users) == 0);
        atomic_store(&hook_plain_ino, (uint64_t)st_users.st_ino);
        atomic_store(&hook_alice_blocks, 8); // 4096 bytes
        CFAbsoluteTime now_t = CFAbsoluteTimeGetCurrent();
        good.at = now_t - 600.0;
        storage_cache_put(sp_home, good, NULL, 0, false, now_t, nil);
        seq = storage_next_seq();
        storage_walk(1, seq, sp_disk, false);
        res = wait_result(seq);
        atomic_store(&hook_plain_ino, 0);
        atomic_store(&hook_alice_blocks, 0);
        header = [res componentsSeparatedByString:@"\n"].firstObject;
        assert(([header containsString:@"\tdone\t4596\t5\t2\t"]));
        long long want_epoch = (long long)floor(good.at + kCFAbsoluteTimeIntervalSince1970);
        assert(([header hasSuffix:[NSString stringWithFormat:@"\t1:1:0\t%lld", want_epoch]]));

        // Disappearance after verification: if alice moves away after pre-seeding, storage_walk
        // retries once unseeded so an outside hard link is NOT silently suppressed to 0 bytes.
        NSString *sp_out = [sp_disk stringByAppendingPathComponent:@"outside"];
        assert([fm createDirectoryAtPath:sp_out withIntermediateDirectories:YES attributes:nil error:nil]);
        NSString *sh_in = [sp_home stringByAppendingPathComponent:@"shared"];
        NSString *sh_out = [sp_out stringByAppendingPathComponent:@"shared"];
        NSData *p8 = [NSMutableData dataWithLength:8192];
        assert([p8 writeToFile:sh_in atomically:NO]);
        assert(link(sh_in.fileSystemRepresentation, sh_out.fileSystemRepresentation) == 0);
        struct stat st_sh;
        assert(lstat(sh_out.fileSystemRepresentation, &st_sh) == 0);
        uint64_t *vseed = malloc(sizeof(uint64_t));
        assert(vseed != NULL);
        vseed[0] = (uint64_t)st_sh.st_ino;
        now_t = CFAbsoluteTimeGetCurrent();
        StorageSplice vmeta = { .device = st_home.st_dev, .inode = (uint64_t)st_home.st_ino,
            .total = (uint64_t)st_sh.st_blocks * 512, .count = 1, .at = now_t };
        storage_cache_put(sp_home, vmeta, vseed, 1, false, now_t, nil);
        NSString *sp_moved = [base stringByAppendingPathComponent:@"sp_alice_moved"];
        strlcpy(hook_vanish_src, sp_home.fileSystemRepresentation, sizeof(hook_vanish_src));
        strlcpy(hook_vanish_dst, sp_moved.fileSystemRepresentation, sizeof(hook_vanish_dst));
        atomic_store(&hook_vanish_trigger_ino, (uint64_t)st_users.st_ino);
        seq = storage_next_seq();
        storage_walk(1, seq, sp_disk, false);
        res = wait_result(seq);
        atomic_store(&hook_vanish_trigger_ino, 0);
        header = [res componentsSeparatedByString:@"\n"].firstObject;
        uint64_t sh_bytes = (uint64_t)st_sh.st_blocks * 512;
        assert(([header containsString:[NSString stringWithFormat:@"\tdone\t%llu\t3\t0\t", sh_bytes]]));

        // Dataless intermediate/target folder is rejected by verify_rel before openat().
        NSString *sp_cloud = [sp_disk stringByAppendingPathComponent:@"Users/cloud_dir"];
        assert([fm createDirectoryAtPath:sp_cloud withIntermediateDirectories:YES attributes:nil error:nil]);
        atomic_store(&hook_cloud_openat_calls, 0);
        atomic_store(&hook_active, true);
        assert(!storage_cache_verify_rel(sp_fd, st_disk.st_dev, "Users/cloud_dir", st_disk.st_dev, 1));
        assert(atomic_load(&hook_cloud_openat_calls) == 0);
        atomic_store(&hook_active, false);
        close(sp_fd);

        // Moving a file into .Trash invalidates a cached .Trash subtree so a
        // subsequent non-refresh ancestor scan keeps the moved bytes in the total.
        storage_cache_invalidate_path(@"/");
        NSString *tr_disk = [base stringByAppendingPathComponent:@"tr_disk"];
        NSString *tr_home = [tr_disk stringByAppendingPathComponent:@"Users/fixture"];
        NSString *tr_trash = [tr_home stringByAppendingPathComponent:@".Trash"];
        NSString *tr_dl = [tr_home stringByAppendingPathComponent:@"Downloads"];
        assert([fm createDirectoryAtPath:tr_trash withIntermediateDirectories:YES attributes:nil error:nil]);
        assert([fm createDirectoryAtPath:tr_dl withIntermediateDirectories:YES attributes:nil error:nil]);
        assert([[NSMutableData dataWithLength:16384] writeToFile:[tr_trash stringByAppendingPathComponent:@"old.bin"] atomically:NO]);
        NSString *tr_movie = [tr_dl stringByAppendingPathComponent:@"movie.bin"];
        assert([[NSMutableData dataWithLength:262144] writeToFile:tr_movie atomically:NO]);
        seq = storage_next_seq();
        storage_walk(1, seq, tr_disk, true);
        NSString *before_total = [wait_result(seq) componentsSeparatedByString:@"\t"][2];
        seq = storage_next_seq();
        storage_walk(1, seq, tr_trash, false);
        (void)wait_result(seq);
        struct stat st_mv;
        assert(lstat(tr_movie.fileSystemRepresentation, &st_mv) == 0);
        NSString *mv_rec = [NSString stringWithFormat:@"%d\t%llu\t0\t%@", st_mv.st_dev, (unsigned long long)st_mv.st_ino, tr_movie];
        assert([fm moveItemAtPath:tr_movie toPath:[tr_trash stringByAppendingPathComponent:@"movie.bin"] error:nil]);
        storage_cache_invalidate_trash(@[mv_rec], @"1");
        seq = storage_next_seq();
        storage_walk(1, seq, tr_disk, false);
        NSString *after_total = [wait_result(seq) componentsSeparatedByString:@"\t"][2];
        assert([after_total isEqualToString:before_total]);

        // A new sibling should not have to read the saved disk's payload.
        NSString *empty = [base stringByAppendingPathComponent:@"untouched"];
        assert([fm createDirectoryAtPath:empty withIntermediateDirectories:YES attributes:nil error:nil]);
        body_reads = 0;
        seq = storage_next_seq();
        storage_walk(1, seq, empty, false);
        assert([wait_result(seq) containsString:@"\tdone\t"] && !body_reads);

        // Even without advancing the clock the first non-empty batch should
        // paint before the final answer. Later progress remains rate limited.
        frozen_now = CFAbsoluteTimeGetCurrent();
        frames = 0;
        seq = storage_next_seq();
        storage_walk(1, seq, clean, true);
        assert(frames == 4); // started, first rows, sized, done with shared amounts
        assert([wait_result(seq) containsString:@"\tdone\t"]);
        frozen_now = 0;

        // Hold the first walker inside the kernel adapter. The second must
        // finish before we let it proceed, and returning must keep its id.
        hook_entered = dispatch_semaphore_create(0);
        hook_release = dispatch_semaphore_create(0);
        assert(!lstat(tr_disk.fileSystemRepresentation, &st));
        atomic_store(&hook_blocked_ino, st.st_ino);
        const char *slow = tr_disk.fileSystemRepresentation, *fast = clean.fileSystemRepresentation;
        uint64_t first = switchblade_mac_storage_scan(1, (const uint8_t *)slow, strlen(slow), 1);
        assert(!dispatch_semaphore_wait(hook_entered, dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC)));
        uint64_t second = switchblade_mac_storage_scan(1, (const uint8_t *)fast, strlen(fast), 0);
        assert(second != first && [wait_result(second) containsString:@"\tdone\t"]);
        assert(switchblade_mac_storage_scan(1, (const uint8_t *)slow, strlen(slow), 0) == first);
        dispatch_semaphore_signal(hook_release);
        assert([wait_result(first) containsString:@"\tdone\t"]);

        check_parent_opens(base);
        check_shared_pass(base);

        storage_cache_invalidate_path(@"/");
        assert([fm removeItemAtPath:base error:nil]);
        puts("storage_dataless_mac_test: ok");
    }
}
