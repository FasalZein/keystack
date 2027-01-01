// One cancellable, physical walk per selected folder. Only the largest two levels
// cross into the launcher. Names are never shell commands or persisted scan logs.
#if !__has_feature(objc_arc)
#error "libs/switchblade_host/mac requires -fobjc-arc"
#endif
#import <Foundation/Foundation.h>
#include "storage_directory.h"
#include "storage_links.h"
#include "storage_cache.h"
#include "storage_cleanup.h"
#include <limits.h>
#include <math.h>
#include <os/lock.h>
#include <pthread.h>
#include <stdatomic.h>
#include <sys/mount.h>
#include "switchblade_internal.h"
#include "switchblade_mac_util.h"

#include "storage_kept.h"
#include "storage_flights.h"
#include "storage_index.h"

static void storage_append_field(NSMutableString *out, NSString *name) {
    NSUInteger len = name.length;
    if (!len) return;
    CFStringInlineBuffer ib;
    CFStringInitInlineBuffer((__bridge CFStringRef)name, &ib, CFRangeMake(0, (CFIndex)len));
    NSUInteger start = 0;
    for (NSUInteger i = 0; i < len; i++) {
        UniChar c = CFStringGetCharacterFromInlineBuffer(&ib, (CFIndex)i);
        NSString *esc = c == '\\' ? @"\\\\" : c == '\t' ? @"\\t" : c == '\r' ? @"\\r" : c == '\n' ? @"\\n" : nil;
        if (!esc) continue;
        // Slice the original NSString so Foundation never strips a leading U+FEFF BOM.
        if (i > start) [out appendString:[name substringWithRange:NSMakeRange(start, i - start)]];
        [out appendString:esc];
        start = i + 1;
    }
    if (start == 0) [out appendString:name];
    else if (start < len) [out appendString:[name substringFromIndex:start]];
}

@interface SBStorageEntry : NSObject
@property(nonatomic, copy) NSString *name;
@property(nonatomic) uint64_t bytes, inode, shared;
@property(nonatomic) BOOL folder;
@property(nonatomic) NSUInteger rank;
@property(nonatomic, strong) NSMutableArray<SBStorageEntry *> *children;
@end
@implementation SBStorageEntry
@end

static SBStorageEntry *storage_entry_new(const char *name, BOOL folder, uint64_t bytes, uint64_t inode, bool with_children) {
    SBStorageEntry *item = [SBStorageEntry new];
    item.name = [NSString stringWithUTF8String:name];
    item.folder = folder;
    item.bytes = bytes;
    item.inode = inode;
    item.rank = NSNotFound;
    if (with_children) item.children = [NSMutableArray array];
    return item;
}

typedef struct {
    char *rel;
    size_t rel_len;
    uint64_t bytes, inode;
    unsigned depth;
    uint32_t parent;
    int fd;
    void *row, *child; // retained SBStorageEntry
    bool held; // fd counts against the scan's open-folder budget
} StorageJob;

static void storage_job_close(StorageJob *j, _Atomic size_t *open_dirs) {
    if (j->fd >= 0) close(j->fd);
    if (j->held) atomic_fetch_sub_explicit(open_dirs, 1, memory_order_relaxed);
    j->fd = -1;
    j->held = false;
}

static void storage_job_release(StorageJob *j, _Atomic size_t *open_dirs) {
    free(j->rel);
    if (j->row) CFRelease(j->row);
    if (j->child) CFRelease(j->child);
    storage_job_close(j, open_dirs);
}

@interface SBStorageScan : NSObject {
@public
    _Atomic uint64_t seq; // a parked walk goes on under a new number
    uint64_t host, available, total, count, skipped, denied, unreadable, deep, entries, shared;
    dev_t device;
    int root_fd;
    NSString *directory, *root;
    uint64_t root_inode;
    CFAbsoluteTime started;
    bool resting, resumed, summed; // storage_parked.h: no thread has it, it was parked once, its tree is added up
    _Atomic bool failed, splice_used;
    bool publishing, stopped, q_init, has_splice;
    StorageSplice splice;
    CFAbsoluteTime nextUpdate;
    os_unfair_lock merge_lock;
    NSMutableArray<SBStorageEntry *> *rows;
    StorageTree tree;
    uint32_t graft;
    StorageInodeSet *links;
    dispatch_group_t jobs;
    dispatch_queue_t worker_queue;
    pthread_mutex_t q_mu;
    pthread_cond_t q_cv;
    struct { StorageJob *items; size_t len, cap; } queue[2]; // [1]: the place's own folders, taken first
    unsigned active, spawned, max_workers;
    _Atomic size_t open_dirs;
    size_t dir_budget;
    attrgroup_t fork;
    bool quiet; // the second pass for shared amounts: no progress screens
}
@end
@implementation SBStorageScan
- (void)dealloc {
    storage_rows_release(tree.rows, STORAGE_INDEX_MAX);
    storage_links_destroy(links);
    for (int l = 0; l < 2; l++) {
        for (size_t i = 0; i < queue[l].len; i++) storage_job_release(&queue[l].items[i], &open_dirs);
        free(queue[l].items);
    }
    if (q_init) { pthread_cond_destroy(&q_cv); pthread_mutex_destroy(&q_mu); }
}
@end

#include "storage_parked.h"

static inline bool storage_precedes(SBStorageEntry *a, SBStorageEntry *b) {
    return a.bytes != b.bytes ? a.bytes > b.bytes : [a.name compare:b.name] != NSOrderedDescending;
}

// Reposition a growing folder in the bounded leaderboard. A folder that falls
// out is still owned by its running tasks and can re-enter as it grows.
static void storage_rank(NSMutableArray<SBStorageEntry *> *rows, NSUInteger limit, SBStorageEntry *item) {
    if (!item.name.length) return;
    NSUInteger cur = item.rank, count = rows.count;
    if (cur != NSNotFound && (cur == 0 || storage_precedes(rows[cur - 1], item))) return;
    if (cur == NSNotFound && count == limit && item.bytes < rows[count - 1].bytes) return;
    NSUInteger lo = 0, hi = cur != NSNotFound ? cur : count;
    while (lo < hi) {
        NSUInteger mid = (lo + hi) / 2;
        if (storage_precedes(rows[mid], item)) lo = mid + 1;
        else hi = mid;
    }
    if (cur != NSNotFound) {
        [rows removeObjectAtIndex:cur];
        [rows insertObject:item atIndex:lo];
        for (NSUInteger i = lo; i <= cur; i++) rows[i].rank = i;
        return;
    }
    if (lo == limit) return;
    [rows insertObject:item atIndex:lo];
    if (rows.count > limit) { rows[limit].rank = NSNotFound; [rows removeLastObject]; }
    for (NSUInteger i = lo; i < rows.count; i++) rows[i].rank = i;
}

#include "storage_snapshot.h"

typedef struct { uint64_t bytes, count, skipped, denied, unreadable, deep, shared; } StorageDelta;
enum { STORAGE_SKIP_DENIED, STORAGE_SKIP_UNREADABLE, STORAGE_SKIP_DEEP };

static void storage_skip(StorageDelta *delta, int reason) {
    delta->skipped++;
    if (reason == STORAGE_SKIP_DENIED) delta->denied++;
    else if (reason == STORAGE_SKIP_UNREADABLE) delta->unreadable++;
    else delta->deep++;
}

static int storage_skip_reason(int err) {
    return (err == EACCES || err == EPERM) ? STORAGE_SKIP_DENIED : STORAGE_SKIP_UNREADABLE;
}

// Merge a worker's batched counts and format/publish snapshots outside merge_lock.
static bool storage_merge(SBStorageScan *s, SBStorageEntry *row, SBStorageEntry *child,
                          StorageDelta delta, uint64_t new_rows, bool rank_row,
                          NSArray<SBStorageEntry *> *top, NSUInteger top_limit, bool force_top) {
    StorageSnap snap = {0};
    NSString *measuring = nil;
    bool emit = false;
    os_unfair_lock_lock(&s->merge_lock);
    s->count += delta.count;
    s->total += delta.bytes;
    s->shared += delta.shared;
    s->skipped += delta.skipped;
    s->denied += delta.denied;
    s->unreadable += delta.unreadable;
    s->deep += delta.deep;
    s->entries += new_rows;
    if (row) {
        row.bytes += delta.bytes;
        row.shared += delta.shared;
        if (rank_row || delta.bytes) storage_rank(s->rows, 512, row);
        if (child && delta.bytes) {
            child.bytes += delta.bytes;
            storage_rank(row.children, 12, child);
        }
    }
    CFAbsoluteTime now = 0;
    bool due = false, drained = false;
    if (!s->publishing && !s->quiet && !storage_away() && s->total && (s->rows.count || top.count)) {
        now = CFAbsoluteTimeGetCurrent();
        due = now >= s->nextUpdate;
    }
    if (top.count && (force_top || due)) {
        NSMutableArray<SBStorageEntry *> *dst = row ? row.children : s->rows;
        for (SBStorageEntry *e in top) { e.rank = NSNotFound; storage_rank(dst, top_limit, e); }
        drained = true;
    }
    if (due && s->rows.count && storage_snap_capture(s, true, &snap)) {
        s->nextUpdate = now + 0.20;
        s->publishing = true;
        measuring = row.name ?: @"";
        emit = true;
    }
    os_unfair_lock_unlock(&s->merge_lock);
    if (emit) {
        storage_snap_emit(&snap, s->directory, @"scan", measuring);
        os_unfair_lock_lock(&s->merge_lock);
        s->publishing = false;
        os_unfair_lock_unlock(&s->merge_lock);
    }
    return drained;
}

// Reject non-folder entries that cannot beat the local top-K before allocating.
static void storage_top_add(NSMutableArray<SBStorageEntry *> *top, NSUInteger limit, const StorageLeaf *leaf) {
    if (top.count == limit) {
        SBStorageEntry *last = top[limit - 1];
        if (leaf->bytes < last.bytes) return;
        if (leaf->bytes == last.bytes) {
            char buf[NAME_MAX + 1];
            bool ascii = true;
            for (const unsigned char *p = (const unsigned char *)leaf->name; *p; p++)
                if (*p >= 0x80) { ascii = false; break; }
            if (ascii && CFStringGetCString((__bridge CFStringRef)last.name, buf, sizeof(buf), kCFStringEncodingASCII) &&
                strcmp(buf, leaf->name) <= 0) return;
        }
    }
    SBStorageEntry *item = storage_entry_new(leaf->name, NO, leaf->bytes, leaf->regular ? leaf->inode : 0, false);
    item.shared = leaf->shared;
    storage_rank(top, limit, item);
}

#include "storage_open.h"

#include "storage_queue.h"

typedef struct {
    uint8_t *buf;
    StorageDelta batch;
    uint64_t new_rows;
    __strong SBStorageEntry *row, *child;
    bool slow;
} StorageWorker;

// While nobody looks the thread runs at background quality of service. Asked
// before every folder, so full speed is back with the next one. (setpriority
// with PRIO_DARWIN_BG is refused on a dispatch thread.)
static void storage_pace(SBStorageScan *s, StorageWorker *w, bool slow) {
    if (w->slow == slow) return;
    qos_class_t usual = s->quiet ? QOS_CLASS_UTILITY : QOS_CLASS_USER_INITIATED;
    if (!pthread_set_qos_class_self_np(slow ? QOS_CLASS_BACKGROUND : usual, 0)) w->slow = slow;
}

static void storage_worker_flush_top(SBStorageScan *s, StorageWorker *w,
                                     NSMutableArray<SBStorageEntry *> *top, NSUInteger top_limit, bool force_top) {
    if (!w->batch.count && !w->batch.skipped && !w->batch.bytes && !w->new_rows && !(force_top && top.count)) return;
    if (storage_merge(s, w->row, w->child, w->batch, w->new_rows, false, top, top_limit, force_top))
        [top removeAllObjects];
    w->batch = (StorageDelta){0};
    w->new_rows = 0;
}

static void storage_worker_flush(SBStorageScan *s, StorageWorker *w) {
    storage_worker_flush_top(s, w, nil, 0, false);
}

static void storage_worker_target(SBStorageScan *s, StorageWorker *w, SBStorageEntry *row, SBStorageEntry *child) {
    if (w->row == row && w->child == child) return;
    storage_worker_flush(s, w);
    w->row = row;
    w->child = child;
}

// A walk that was parked opens its folders by path. What is there now may be
// another folder, or another disk: that one is not part of the place.
static bool storage_job_again(SBStorageScan *s, StorageJob *job, int fd) {
    struct stat now;
    if (fstat(fd, &now)) return false;
    storage_resolve_real_id(fd, &now);
    if (now.st_dev != s->device) return false;
    if (now.st_ino != job->inode) job->bytes = now.st_blocks > 0 ? (uint64_t)now.st_blocks * 512 : 0;
    job->inode = now.st_ino;
    return true;
}

static bool storage_process_job(SBStorageScan *s, StorageWorker *w, StorageJob *job, StorageJob *next_out) {
    SBStorageEntry *row = job->row ? (__bridge_transfer SBStorageEntry *)job->row : nil;
    SBStorageEntry *child = job->child ? (__bridge_transfer SBStorageEntry *)job->child : nil;
    char *rel = job->rel;
    size_t rel_len = job->rel_len;
    unsigned depth = job->depth;
    int fd = job->fd;
    bool held = job->held;
    if (storage_fate(s) == StorageOver) {
        storage_job_close(job, &s->open_dirs);
        free(rel);
        return false;
    }
    if (depth == 0) {
        fd = s->root_fd;
        storage_worker_target(s, w, nil, nil);
    } else {
        bool by_path = fd < 0;
        if (by_path) fd = storage_open_rel(s->root_fd, rel, rel_len);
        // Deleted, moved or covered by a disk while the walk was parked: nothing to count.
        if (by_path && s->resumed && (fd < 0 ? errno == ENOENT : !storage_job_again(s, job, fd))) {
            if (fd >= 0) close(fd);
            free(rel);
            return false;
        }
        if (fd < 0) {
            int reason = storage_skip_reason(errno);
            storage_worker_target(s, w, row, child);
            storage_skip(&w->batch, reason);
            free(rel);
            return false;
        }
        if (depth == 1) {
            row = storage_entry_new(rel, YES, 0, job->inode, true);
            child = nil;
            storage_worker_target(s, w, row, nil);
            (void)storage_merge(s, row, nil, (StorageDelta){ .bytes = job->bytes, .count = 1 }, 1, true, nil, 0, false);
        } else {
            if (depth == 2) {
                const char *slash = strrchr(rel, '/');
                child = storage_entry_new(slash ? slash + 1 : rel, YES, 0, job->inode, false);
            }
            storage_worker_target(s, w, row, child);
            w->batch.bytes += job->bytes;
            w->batch.count++;
        }
    }

    uint32_t branch = storage_branch_begin(&s->tree, job->inode, job->parent, job->bytes);
    __block StorageBranch local = {0};
    enum { PENDING_CAP = 64 };
    StorageJob pending_buf[PENDING_CAP], *pending = pending_buf;
    __block size_t pending_len = 0;
    __block unsigned seen = 0, last_top_seen = 0;
    NSUInteger top_limit = depth == 0 ? 512 : 12;
    __block NSMutableArray<SBStorageEntry *> *top = nil;

    bool ok = storage_read_directory_fork(fd, w->buf, STORAGE_BULK_BUF_SIZE, s->fork, ^bool(const StorageLeaf *leaf) {
        int err = leaf ? 0 : errno;
        if ((++seen & 255) == 0 && storage_fate(s) == StorageOver) return false;
        if (!leaf) { local.skipped++; storage_skip(&w->batch, storage_skip_reason(err)); return true; }
        if (leaf->device != s->device || leaf->mount) return true;
        if (leaf->folder) {
            if (storage_leaf_skip_dataless(leaf)) { local.skipped++; storage_skip(&w->batch, STORAGE_SKIP_UNREADABLE); return true; }
            if (depth >= 256) { local.skipped++; storage_skip(&w->batch, STORAGE_SKIP_DEEP); return true; }
            if (s->has_splice && depth >= 1 && leaf->device == s->splice.device &&
                (uint64_t)leaf->inode == s->splice.inode &&
                !atomic_exchange_explicit(&s->splice_used, true, memory_order_relaxed)) {
                StorageDelta d = { leaf->bytes + s->splice.total, 1 + s->splice.count,
                    s->splice.skipped, s->splice.denied, s->splice.unreadable, s->splice.deep, s->splice.shared };
                s->graft = storage_branch_begin(&s->tree, leaf->inode, branch, leaf->bytes);
                storage_branch_end(&s->tree, s->graft, (StorageBranch){ .bytes = s->splice.total, .count = s->splice.count,
                    .skipped = (uint32_t)s->splice.skipped, .shared = s->splice.shared });
                SBStorageEntry *sc = depth == 1 ? storage_entry_new(leaf->name, YES, 0, leaf->inode, false) : child;
                (void)storage_merge(s, row, sc, d, 0, false, nil, 0, false);
                return true;
            }
            size_t nlen = strlen(leaf->name), rlen = rel_len ? rel_len + 1 + nlen : nlen;
            char *sub_rel = malloc(rlen + 1);
            if (!sub_rel) { storage_skip(&w->batch, STORAGE_SKIP_UNREADABLE); return true; }
            if (rel_len) { memcpy(sub_rel, rel, rel_len); sub_rel[rel_len] = '/'; memcpy(sub_rel + rel_len + 1, leaf->name, nlen + 1); }
            else memcpy(sub_rel, leaf->name, nlen + 1);
            if (pending_len == PENDING_CAP) {
                size_t dropped = storage_queue_push(s, pending, PENDING_CAP - 1);
                while (dropped--) storage_skip(&w->batch, STORAGE_SKIP_UNREADABLE);
                pending[0] = pending[PENDING_CAP - 1];
                pending_len = 1;
            }
            // Open from the parent while it is open: no path lookup later and
            // no link followed. Past the budget the folder is opened by path.
            int sub_fd = -1;
            bool held = atomic_fetch_add_explicit(&s->open_dirs, 1, memory_order_relaxed) < s->dir_budget;
            if (held) sub_fd = openat(fd, leaf->name, storage_open_flags);
            if (sub_fd < 0 && held) { atomic_fetch_sub_explicit(&s->open_dirs, 1, memory_order_relaxed); held = false; }
            else if (!held) atomic_fetch_sub_explicit(&s->open_dirs, 1, memory_order_relaxed);
            pending[pending_len++] = (StorageJob){
                sub_rel, rlen, leaf->bytes, leaf->inode, depth + 1, branch, sub_fd,
                row ? (__bridge_retained void *)row : NULL, child ? (__bridge_retained void *)child : NULL, held,
            };
            return true;
        }
        // One data stream has one clone id across its copies and hard links;
        // charge it once. Without a clone id (not APFS) hard links share the inode.
        bool dup = false;
        uint64_t key = storage_leaf_key(leaf);
        if (key) {
            int lr = storage_links_insert(s->links, key);
            if (lr == STORAGE_LINK_DUP) dup = true;
            else if (lr == STORAGE_LINK_OOM) {
                atomic_store_explicit(&s->failed, true, memory_order_relaxed);
                storage_skip(&w->batch, STORAGE_SKIP_UNREADABLE);
                pthread_mutex_lock(&s->q_mu);
                s->stopped = true;
                pthread_cond_broadcast(&s->q_cv);
                pthread_mutex_unlock(&s->q_mu);
                return false;
            }
        }
        w->batch.count++;
        local.count++;
        if (!dup) {
            local.bytes += leaf->bytes;
            local.shared += leaf->shared;
            w->batch.bytes += leaf->bytes;
            w->batch.shared += leaf->shared;
            if (depth == 0 || (depth == 1 && leaf->bytes > 0)) {
                if (depth == 0) w->new_rows++;
                if (!top) top = [NSMutableArray arrayWithCapacity:MIN(top_limit, 16u)];
                storage_top_add(top, top_limit, leaf);
            }
        }
        if (w->batch.count >= 512) {
            // Drain root top-K only when a snapshot is actually due to avoid re-ranking churn.
            if (depth == 0 && top.count && seen - last_top_seen >= 4096) { last_top_seen = seen; storage_worker_flush_top(s, w, top, top_limit, false); }
            else storage_worker_flush(s, w);
        }
        return true;
    });
    if (!ok) {
        local.skipped++;
        storage_skip(&w->batch, storage_skip_reason(errno));
        if (!depth) atomic_store_explicit(&s->failed, true, memory_order_relaxed);
    }
    storage_branch_end(&s->tree, branch, local);
    if (top.count) storage_worker_flush_top(s, w, top, top_limit, true);

    bool has_next = false;
    if (pending_len > 1) {
        size_t dropped = storage_queue_push(s, pending, pending_len - 1);
        while (dropped--) storage_skip(&w->batch, STORAGE_SKIP_UNREADABLE);
    }
    if (pending_len >= 1) {
        StorageJob last = pending[pending_len - 1];
        const char *slash = strrchr(last.rel, '/');
        bool live = storage_fate(s) != StorageOver && !atomic_load_explicit(&s->failed, memory_order_relaxed);
        int sub_fd = !live ? -1 : last.fd >= 0 ? last.fd : openat(fd, slash ? slash + 1 : last.rel, storage_open_flags);
        if (sub_fd >= 0) { last.fd = sub_fd; *next_out = last; has_next = true; }
        else { if (live) storage_skip(&w->batch, storage_skip_reason(errno)); storage_job_release(&last, &s->open_dirs); }
    }
    if (fd != s->root_fd) close(fd);
    if (held) atomic_fetch_sub_explicit(&s->open_dirs, 1, memory_order_relaxed);
    free(rel);
    return has_next;
}

static void storage_worker(SBStorageScan *s) {
    uint8_t *buf = malloc(STORAGE_BULK_BUF_SIZE);
    if (!buf) {
        pthread_mutex_lock(&s->q_mu);
        if (s->spawned > 0 && --s->spawned == 0) {
            atomic_store_explicit(&s->failed, true, memory_order_relaxed);
            s->stopped = true;
            pthread_cond_broadcast(&s->q_cv);
        }
        pthread_mutex_unlock(&s->q_mu);
        return;
    }
    G2DatalessGuard guard = g2_dataless_enter();
    StorageWorker w = { .buf = buf };
    StorageJob job;
    bool have = storage_queue_pop(s, &job, false, true);
    while (have) {
        StorageJob next;
        bool has_next = false;
        storage_pace(s, &w, storage_away());
        @autoreleasepool { has_next = storage_process_job(s, &w, &job, &next); }
        if (has_next && storage_fate(s) != StorageRests) { job = next; continue; }
        if (has_next && storage_queue_push(s, &next, 1)) storage_skip(&w.batch, STORAGE_SKIP_UNREADABLE);
        if (storage_queue_pop(s, &job, true, false)) continue;
        storage_worker_flush(s, &w);
        w.row = nil;
        w.child = nil;
        have = storage_queue_pop(s, &job, true, true);
    }
    storage_worker_flush(s, &w);
    w.row = nil;
    w.child = nil;
    free(buf);
    storage_pace(s, &w, false);
    g2_dataless_leave(guard);
}

#include "storage_project.h"

// One walk counts sizes; sized is nil then. A second quiet walk of the same
// place reads the extent flags for the shared amounts and replaces the sized
// screen, or ends it unchanged as done when it cannot finish.
static void storage_walk_as(uint64_t host, uint64_t seq, NSString *root, bool refresh, NSString *sized);
static void storage_walk(uint64_t host, uint64_t seq, NSString *root, bool refresh) {
    storage_walk_as(host, seq, root, refresh, nil);
}

#include "storage_shared.h"

static void storage_check_shared(uint64_t host, uint64_t seq, NSString *root, NSString *sized) {
    if (!sized || !storage_counted(seq)) return;
    storage_walk_as(host, seq, root, true, sized);
}

static void storage_walk_count(SBStorageScan *s, NSString *sized);

static void storage_walk_as(uint64_t host, uint64_t seq, NSString *root, bool refresh, NSString *sized) {
    if (!storage_current(seq)) return;
    SBStorageScan *s = [SBStorageScan new];
    s->fork = sized ? STORAGE_FORK_SHARED : STORAGE_FORK_WALK;
    s->quiet = sized != nil;
    s->host = host;
    s->seq = seq;
    s->root_fd = -1;
    s->merge_lock = OS_UNFAIR_LOCK_INIT;
    G2DatalessGuard guard = g2_dataless_enter();
    struct stat base;
    int fd = storage_open_root(root.fileSystemRepresentation, storage_open_flags, &base);
    s->root = root;
    if (fd < 0) {
        StorageDelta delta = {0};
        storage_skip(&delta, storage_skip_reason(errno));
        s->skipped = delta.skipped; s->denied = delta.denied; s->unreadable = delta.unreadable; s->deep = delta.deep;
        g2_dataless_leave(guard);
        if (sized) { storage_settle(host, seq, sized); return; }
        StorageSnap snap;
        (void)storage_snap_capture(s, false, &snap);
        storage_snap_emit(&snap, nil, @"error", nil);
        return;
    }
    struct statfs volume;
    if (fstatfs(fd, &volume) == 0) s->available = (uint64_t)volume.f_bavail * volume.f_bsize;
    s->root_fd = fd;
    s->device = base.st_dev;
    s->root_inode = base.st_ino;
    s->directory = storage_place(root);
    if (!sized) storage_snap_started(s);
    NSString *projected = nil;
    if (!refresh && (projected = storage_project(s, base.st_ino))) {
        close(fd);
        g2_dataless_leave(guard);
        storage_check_shared(host, seq, root, projected);
        return;
    }
    s->rows = [NSMutableArray array];
    s->links = storage_links_create();
    s->started = CFAbsoluteTimeGetCurrent();
    if (!refresh && s->links) {
        StorageSplice sp = {0};
        uint64_t *seed = NULL; size_t seed_n = 0; bool seed_z = false;
        if (storage_cache_lookup(root, fd, s->device, s->started, &sp, &seed, &seed_n, &seed_z)) {
            bool ok = !seed_z || storage_links_insert(s->links, 0) != STORAGE_LINK_OOM;
            for (size_t i = 0; ok && i < seed_n; i++)
                if (storage_links_insert(s->links, seed[i]) == STORAGE_LINK_OOM) ok = false;
            free(seed);
            if (ok) { s->splice = sp; s->has_splice = true; }
            else { storage_links_destroy(s->links); s->links = storage_links_create(); }
        }
    }
    if (!s->links) {
        close(fd);
        s->root_fd = -1;
        if (sized) { g2_dataless_leave(guard); storage_settle(host, seq, sized); return; }
        StorageSnap snap;
        (void)storage_snap_capture(s, false, &snap);
        storage_snap_emit(&snap, nil, @"error", nil);
        g2_dataless_leave(guard);
        return;
    }
    s->jobs = dispatch_group_create();
    s->worker_queue = dispatch_get_global_queue(sized ? QOS_CLASS_UTILITY : QOS_CLASS_USER_INITIATED, 0);
    pthread_mutex_init(&s->q_mu, NULL);
    pthread_cond_init(&s->q_cv, NULL);
    s->q_init = true;
    s->max_workers = storage_worker_limit();
    s->dir_budget = storage_dir_budget(s->max_workers);
    // Publish the first useful batch immediately. storage_merge rate-limits
    // subsequent snapshots, not the newly selected folder's first picture.
    s->nextUpdate = 0;
    s->queue[0].items = malloc(sizeof(StorageJob));
    if (s->queue[0].items) {
        s->queue[0].items[0] = (StorageJob){ .fd = -1, .depth = 0, .inode = base.st_ino };
        s->queue[0].len = s->queue[0].cap = 1;
    } else atomic_store_explicit(&s->failed, true, memory_order_relaxed);
    g2_dataless_leave(guard);
    if (sized || storage_own(s)) storage_walk_count(s, sized);
    else close(fd);
}

#include "storage_walk.h"

uint64_t switchblade_mac_storage_scan(uint64_t host, const uint8_t *path, uint64_t len, uint64_t refresh) {
    if (!len) {
        uint64_t seq = storage_next_seq();
        return refresh && switchblade_desktop_live_host(host) && storage_clear_index() ? seq : 0;
    }
    if (!path || len > 4096 || path[0] != '/' || memchr(path, 0, len)) return 0;
    uint64_t target = switchblade_desktop_live_host(host);
    NSString *root = [[NSString alloc] initWithBytes:path length:(NSUInteger)len encoding:NSUTF8StringEncoding];
    if (!root || !target) return 0;
    bool bypass = refresh != 0, resume = false, ready = false;
    uint64_t seq = storage_select(root, bypass, &resume, &ready);
    if (ready) switchblade_desktop_notify_host(target, SWITCHBLADE_MENU_STORAGE_READY);
    SBStorageScan *parked = seq && resume ? storage_wake(seq) : nil;
    if (parked) dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{ @autoreleasepool { storage_walk_count(parked, nil); } });
    if (!seq || resume) return seq;
    if (bypass) storage_cache_invalidate_path(root);
    // Run each walk independently so a cancelled scan never stalls its replacement.
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        @autoreleasepool {
            if (ready) storage_check_shared(target, seq, root, storage_seeded(seq));
            else storage_walk(target, seq, root, bypass);
        }
    });
    return seq;
}

void switchblade_storage_on_visible(bool visible) { storage_hidden = !visible; }
uint64_t switchblade_mac_storage_watch(uint64_t host, uint64_t watched) {
    (void)host;
    storage_left = !watched;
    return 1;
}

uint64_t switchblade_mac_storage_read(uint64_t host, uint8_t *buf, uint64_t cap) {
    (void)host;
    return storage_selected_read(buf, cap);
}

uint64_t switchblade_mac_storage_trash(uint64_t host, const uint8_t *bytes, uint64_t len) {
    uint64_t target = switchblade_desktop_live_host(host);
    if (!target || !bytes || !len || len > 512 * 1024 || memchr(bytes, 0, len)) return 0;
    NSString *text = [[NSString alloc] initWithBytes:bytes length:len encoding:NSUTF8StringEncoding];
    NSArray<NSString *> *records = [text componentsSeparatedByString:@"\n"];
    if (!records.count || records.count > 512) return 0;
    uint64_t seq = storage_next_seq();
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        @autoreleasepool {
            NSMutableArray<NSString *> *dests = [NSMutableArray array];
            NSString *result = storage_recycle(records, NSHomeDirectory(), ^BOOL(NSURL *url) {
                NSURL *dest = nil;
                BOOL ok = [NSFileManager.defaultManager trashItemAtURL:url resultingItemURL:&dest error:nil];
                if (ok && dest.path.length) [dests addObject:dest.path];
                return ok;
            });
            storage_cache_invalidate_trash(records, result);
            for (NSString *dest in dests) storage_cache_invalidate_path(dest);
            // Recheck saved projections after a move, without erasing unrelated roots.
            if ([result containsString:@"1"]) storage_expire_projections();
            storage_publish(target, seq, [NSString stringWithFormat:@"%llu\ttrash\t%@\n", seq, result], true);
        }
    });
    return seq;
}

#include <copyfile.h>
#include <stdio.h>

static uint64_t mac_file_stamp(const struct stat *s) {
    uint64_t key = UINT64_C(14695981039346656037);
    const uint64_t facts[] = {s->st_dev, s->st_ino, s->st_size, s->st_mtimespec.tv_sec, s->st_mtimespec.tv_nsec, s->st_mode};
    for (size_t i = 0; i < sizeof(facts) / sizeof(*facts); i++) key = (key ^ facts[i]) * UINT64_C(1099511628211);
    return key;
}

// Copy only into a fresh sibling, including metadata such as quarantine. Keep
// the real name free until all bytes, mode and close have succeeded.
static BOOL mac_publish_copy(NSString *from, NSString *to, uint64_t expected) {
    NSString *stage = [to.stringByDeletingLastPathComponent stringByAppendingPathComponent:@".keystack-copy-XXXXXX"];
    char tmp[PATH_MAX];
    if (![stage getFileSystemRepresentation:tmp maxLength:sizeof(tmp)]) return NO;
    int input = open(from.fileSystemRepresentation, O_RDONLY | O_CLOEXEC | O_NOFOLLOW_ANY | O_NONBLOCK);
    if (input < 0) return NO;
    struct stat file, created, pending;
    if (fstat(input, &file) || mac_file_stamp(&file) != expected) { close(input); return NO; }
    int output = mkstemp(tmp);
    if (output < 0) { close(input); return NO; }
    BOOL owned = !fstat(output, &created);
    BOOL ok = owned && !fcopyfile(input, output, NULL, COPYFILE_ALL) &&
        !fstat(input, &file) && mac_file_stamp(&file) == expected &&
        !fchmod(output, file.st_mode & 0777) && !fsync(output);
    if (close(output)) ok = NO;
    close(input);
    if (!owned || lstat(tmp, &pending) || pending.st_dev != created.st_dev || pending.st_ino != created.st_ino) return NO;
    if (ok && pending.st_size == file.st_size && !renamex_np(tmp, to.fileSystemRepresentation, RENAME_EXCL)) return YES;
    unlink(tmp);
    return NO;
}

// The file picker passes the observed stamp back after review. Refuse symlinks,
// foreign owners, protected locations and replacement. Never fall back to unlink.
uint64_t switchblade_mac_file_change(uint64_t op, const uint8_t *src, uint64_t n,
                                     const uint8_t *dst, uint64_t m, uint64_t expected) {
    if (!src || !n || n >= PATH_MAX || memchr(src, 0, n) || m >= PATH_MAX) return 0;
    NSString *from = [[NSString alloc] initWithBytes:src length:n encoding:NSUTF8StringEncoding];
    NSString *home = NSHomeDirectory();
    if (!from || !storage_cleanup_path(from, home)) return 0;
    int fd = open(from.fileSystemRepresentation, O_EVTONLY | O_CLOEXEC | O_NOFOLLOW_ANY);
    if (fd < 0) return 0;
    struct stat info, root;
    BOOL safe = fstat(fd, &info) == 0 && S_ISREG(info.st_mode) && info.st_uid == getuid() &&
        stat(home.fileSystemRepresentation, &root) == 0 && root.st_dev == info.st_dev &&
        !(info.st_flags & (SF_FIRMLINK | SF_RESTRICTED));
    close(fd);
    if (!safe) return 0;
    if (!op) return mac_file_stamp(&info);
    if (!expected || expected != mac_file_stamp(&info)) return 0;
    if (op == 3) {
        NSString *record = [NSString stringWithFormat:@"%@\t%@\t0\t%@", @(info.st_dev), @(info.st_ino), from];
        return storage_recycle_one(record, home, ^BOOL(NSURL *url) {
            return [NSFileManager.defaultManager trashItemAtURL:url resultingItemURL:NULL error:NULL];
        });
    }
    if (!dst || !m || memchr(dst, 0, m)) return 0;
    NSString *to = [[NSString alloc] initWithBytes:dst length:m encoding:NSUTF8StringEncoding];
    if (!to || !storage_cleanup_path(to, home)) return 0;
    int parent = open(to.stringByDeletingLastPathComponent.fileSystemRepresentation,
                      O_EVTONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW_ANY);
    if (parent < 0) return 0;
    close(parent);
    if (op == 1) return renamex_np(from.fileSystemRepresentation, to.fileSystemRepresentation, RENAME_EXCL) == 0;
    if (op == 2) return mac_publish_copy(from, to, expected);
    return 0;
}
