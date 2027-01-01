// Live application discovery for Switchblade (libs/switchblade_host/mac/watch_mac.m).
//
// No FSEvents stream and no file watcher: the file index refreshes on demand (entry into File Search
// and Reindex), so this module only keeps the application catalog current with vnode sources, all
// idle when nothing changes (0.00% CPU):
//  - apps:  one nonrecursive vnode watch per existing catalog root directory and per plain subfolder
//           up to two levels below it, the folders the scanner reads (sys_mac.m app_sub_dirs). Adding,
//           removing or renaming a bundle in one rewrites that directory and wakes it; the wake is debounced
//           400 ms and scanned on a single-flight serial queue so a Finder copy, DMG drag or Cask
//           stage settles first. Changes deep inside an existing bundle are not observed; Reindex
//           and the running-app notifications cover them.
//  - home:  a vnode watch on $HOME so a later ~/Applications folder is picked up without polling.
//
// Every wake-up is coalesced into one SWITCHBLADE_MENU_APPS_READY host event, and the apps delta also
// reports which .app bundles changed so the renderer evicts just those icons.
#import <Cocoa/Cocoa.h>
#include <dirent.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include "switchblade_internal.h"
#include "switchblade_mac_util.h"

#define WATCH_APPS_TSV_CAP     1048576u  // 1 MiB: matches HostReadOp.ScanApps / WatchDrainApps
#define WATCH_ROOT_CAP         5u
#define WATCH_HOME_APPS_IX     4u        // ~/Applications: the only root that may appear or vanish
#define WATCH_APPS_DEBOUNCE_MS 400
#define WATCH_TIMER_LEEWAY_MS  50
#define WATCH_SUBDIR_DEPTH     2u        // sys_mac.m SB_APP_SUBDIR_DEPTH: keep the two equal
#define WATCH_SUBDIR_CAP       256u      // one descriptor each; a bound for very crowded roots

typedef struct {
    char   **items;
    uint32_t len;
    uint32_t cap;
} WatchPaths;

typedef struct WatchState {
    void             *ctx;
    Gui2AsyncNotifyCb notify;
    Gui2IconPathCb    evict;
    Gui2IconWipeCb    wipe;

    char              home[PATH_MAX];
    char              cache[1024];
    char              roots[WATCH_ROOT_CAP][PATH_MAX];

    dispatch_queue_t  watch_q;
    dispatch_queue_t  apps_scan_q;

    // Owned by watch_q.
    dispatch_source_t root_src[WATCH_ROOT_CAP];
    dispatch_source_t home_src;
    dispatch_source_t apps_timer;
    // Plain subfolders of the roots by path, re-listed after every root or subfolder event.
    NSMutableDictionary<NSString *, dispatch_source_t> *sub_src;

    atomic_bool       shutdown;
    atomic_bool       apps_dirty;
    atomic_bool       apps_inflight;
    atomic_bool       apps_wake_pending;
    atomic_bool       apps_ignore_cache;
    atomic_bool       apps_wipe_pending;

    // Published scan result, shared with the main-thread drain.
    pthread_mutex_t   pend_mu;
    char             *apps_tsv;
    uint64_t          apps_len;
    WatchPaths        changed;

    // Scanner scratch, owned by apps_scan_q.
    char             *apps_scratch;
} WatchState;

static WatchState *g_watch = NULL;
static pthread_mutex_t g_watch_mu = PTHREAD_MUTEX_INITIALIZER;

#ifdef SWITCHBLADE_WATCH_TEST
// Test builds replace the four system roots with synthetic folders; ~/Applications still derives
// from the home passed to gui2_watch_start. An empty string leaves that slot unwatched.
const char *g_watch_test_roots[WATCH_HOME_APPS_IX];
#endif

static void watch_paths_free(WatchPaths *l) {
    for (uint32_t i = 0; i < l->len; i++) free(l->items[i]);
    free(l->items);
    l->items = NULL;
    l->len = 0;
    l->cap = 0;
}

static void watch_paths_add(WatchPaths *l, const char *path, uint32_t len) {
    if (len == 0 || len >= PATH_MAX) return;
    if (l->len == l->cap) {
        uint32_t cap = l->cap ? l->cap * 2u : 16u;
        char **items = realloc(l->items, (size_t)cap * sizeof(char *));
        if (!items) return;
        l->items = items;
        l->cap = cap;
    }
    char *copy = malloc((size_t)len + 1u);
    if (!copy) return;
    memcpy(copy, path, len);
    copy[len] = '\0';
    l->items[l->len++] = copy;
}

// Copies a path, preferring its canonical form so a home passed through a symlink (/tmp, /var)
// names the same directory the scanner reports.
static bool watch_copy_path(char *dst, const uint8_t *src, uint64_t len) {
    char tmp[PATH_MAX];
    if (!dst || !g2_copy_nul_bytes(tmp, sizeof(tmp), src, len)) return false;
    char resolved[PATH_MAX];
    if (realpath(tmp, resolved)) {
        size_t rlen = strlen(resolved);
        if (rlen > 0 && rlen < PATH_MAX) {
            memcpy(dst, resolved, rlen + 1u);
            return true;
        }
    }
    memcpy(dst, tmp, (size_t)len + 1u);
    return true;
}

static void watch_fill_roots(WatchState *w) {
    static const char *const system_roots[WATCH_HOME_APPS_IX] = {
        "/Applications",
        "/System/Applications",
        // Nonrecursive watches: Utilities needs its own even though it lives under the root above.
        "/System/Applications/Utilities",
        "/System/Library/CoreServices/Applications",
    };
    for (uint32_t i = 0; i < WATCH_HOME_APPS_IX; i++) {
        const char *r = system_roots[i];
#ifdef SWITCHBLADE_WATCH_TEST
        r = g_watch_test_roots[i] ? g_watch_test_roots[i] : "";
#endif
        (void)snprintf(w->roots[i], PATH_MAX, "%s", r);
    }
    (void)snprintf(w->roots[WATCH_HOME_APPS_IX], PATH_MAX, "%s/Applications", w->home);
}

// -----------------------------------------------------------------------------
// Apps: 400 ms trailing debounce, single-flight scan on apps_scan_q
// -----------------------------------------------------------------------------

static void watch_apps_scan_loop(WatchState *w);

static void watch_kick_apps_scan(WatchState *w) {
    if (atomic_load(&w->shutdown)) return;
    if (atomic_exchange(&w->apps_inflight, true)) return;
    dispatch_async(w->apps_scan_q, ^{
        watch_apps_scan_loop(w);
    });
}

static void arm_apps_timer(WatchState *w) {
    if (atomic_load(&w->shutdown)) return;
    if (!w->apps_timer) {
        w->apps_timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, w->watch_q);
        if (!w->apps_timer) return;
        dispatch_source_set_event_handler(w->apps_timer, ^{
            if (atomic_load(&w->shutdown)) return;
            atomic_store(&w->apps_dirty, true);
            watch_kick_apps_scan(w);
        });
        dispatch_resume(w->apps_timer);
    }
    // Trailing: each new event pushes the deadline out, so a copy in progress settles first.
    dispatch_source_set_timer(
        w->apps_timer,
        dispatch_time(DISPATCH_TIME_NOW, (int64_t)((uint64_t)WATCH_APPS_DEBOUNCE_MS * NSEC_PER_MSEC)),
        DISPATCH_TIME_FOREVER,
        (uint64_t)WATCH_TIMER_LEEWAY_MS * NSEC_PER_MSEC
    );
}

static void watch_app_changed_cb(void *ctx, const uint8_t *path, uint32_t len) {
    WatchState *w = (WatchState *)ctx;
    if (!w || !path || len == 0) return;
    pthread_mutex_lock(&w->pend_mu);
    watch_paths_add(&w->changed, (const char *)path, len);
    pthread_mutex_unlock(&w->pend_mu);
}

static void watch_apps_scan_loop(WatchState *w) {
    while (!atomic_load(&w->shutdown) && atomic_exchange(&w->apps_dirty, false)) {
        uint64_t ignore = atomic_exchange(&w->apps_ignore_cache, false) ? 1u : 0u;
        uint64_t n = gui2_sys_scan_apps_ex(
            (const uint8_t *)w->cache, (uint64_t)strlen(w->cache), ignore,
            (uint8_t *)w->apps_scratch, WATCH_APPS_TSV_CAP,
            watch_app_changed_cb, w
        );
        pthread_mutex_lock(&w->pend_mu);
        if (n > WATCH_APPS_TSV_CAP) n = WATCH_APPS_TSV_CAP;
        if (n) memcpy(w->apps_tsv, w->apps_scratch, (size_t)n);
        w->apps_len = n;
        pthread_mutex_unlock(&w->pend_mu);
        if (!atomic_exchange(&w->apps_wake_pending, true) && w->notify) {
            w->notify(w->ctx, SWITCHBLADE_MENU_APPS_READY);
        }
    }
    atomic_store(&w->apps_inflight, false);
    // A dirty flag set between the loop test and the inflight clear must still schedule a scan.
    if (atomic_load(&w->apps_dirty)) watch_kick_apps_scan(w);
}

// -----------------------------------------------------------------------------
// Vnode sources, all owned by watch_q
// -----------------------------------------------------------------------------

static void watch_sync_home_apps(WatchState *w);

static bool watch_is_dir(const char *path) {
    struct stat st;
    return path[0] != '\0' && stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

// One open O_EVTONLY descriptor per source, closed by its cancel handler.
static dispatch_source_t watch_vnode_source(WatchState *w, const char *path, unsigned long mask) {
    if (g2_path_is_dataless(path)) return NULL;
    G2DatalessGuard guard = g2_dataless_enter();
    int fd = open(path, O_EVTONLY | O_CLOEXEC);
    g2_dataless_leave(guard);
    if (fd < 0) return NULL;
    dispatch_source_t src = dispatch_source_create(DISPATCH_SOURCE_TYPE_VNODE, (uintptr_t)fd, mask, w->watch_q);
    if (!src) {
        close(fd);
        return NULL;
    }
    dispatch_source_set_cancel_handler(src, ^{
        close(fd);
    });
    return src;
}

static void watch_cancel(__strong dispatch_source_t *src) {
    if (!*src) return;
    dispatch_source_cancel(*src);
    *src = NULL;
}

// The same folders sys_mac.m app_sub_dirs walks: never a bundle (*.app), a symlink, a dot folder or a
// dataless (iCloud) placeholder, down to WATCH_SUBDIR_DEPTH below the root.
static void watch_list_subdirs(const char *dir, uint32_t depth, NSMutableSet<NSString *> *out) {
    if (depth > WATCH_SUBDIR_DEPTH || out.count >= WATCH_SUBDIR_CAP || g2_path_is_dataless(dir)) return;
    DIR *d = opendir(dir);
    if (!d) return;
    NSMutableArray<NSString *> *found = [NSMutableArray array];
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (de->d_name[0] == '.') continue;
        size_t nl = strlen(de->d_name);
        if (nl >= 4u && strcasecmp(de->d_name + nl - 4u, ".app") == 0) continue;
        char sub[PATH_MAX];
        if (snprintf(sub, sizeof(sub), "%s/%s", dir, de->d_name) >= (int)sizeof(sub)) continue;
        struct stat lst;
        if (lstat(sub, &lst) != 0 || !S_ISDIR(lst.st_mode) || g2_flags_dataless(lst.st_flags)) continue;
        NSString *s = [NSString stringWithUTF8String:sub];
        if (s) [found addObject:s];
    }
    closedir(d);
    for (NSString *s in found) {
        if (out.count >= WATCH_SUBDIR_CAP) return;
        [out addObject:s];
        watch_list_subdirs(s.fileSystemRepresentation, depth + 1u, out);
    }
}

static void watch_sync_subdirs(WatchState *w);

static void watch_arm_subdir(WatchState *w, NSString *path) {
    const unsigned long mask = DISPATCH_VNODE_WRITE | DISPATCH_VNODE_DELETE | DISPATCH_VNODE_RENAME |
                               DISPATCH_VNODE_REVOKE;
    dispatch_source_t src = watch_vnode_source(w, path.fileSystemRepresentation, mask);
    if (!src) return;
    dispatch_source_set_event_handler(src, ^{
        if (atomic_load(&w->shutdown)) return;
        unsigned long got = dispatch_source_get_data(src);
        if ((got & (DISPATCH_VNODE_DELETE | DISPATCH_VNODE_RENAME | DISPATCH_VNODE_REVOKE)) && w->sub_src[path] == src) {
            dispatch_source_cancel(src);
            [w->sub_src removeObjectForKey:path];
        }
        watch_sync_subdirs(w);
        arm_apps_timer(w);
    });
    dispatch_resume(src);
    w->sub_src[path] = src;
}

// Watches exactly the current subfolders: new ones are armed, gone ones cancelled, and a folder
// that is itself a root (/System/Applications/Utilities) keeps only its root watch.
static void watch_sync_subdirs(WatchState *w) {
    if (atomic_load(&w->shutdown) || !w->sub_src) return;
    @autoreleasepool {
        NSMutableSet<NSString *> *want = [NSMutableSet set];
        G2DatalessGuard guard = g2_dataless_enter();
        for (uint32_t i = 0; i < WATCH_ROOT_CAP; i++) {
            if (w->roots[i][0] != '\0') watch_list_subdirs(w->roots[i], 1u, want);
        }
        g2_dataless_leave(guard);
        for (uint32_t i = 0; i < WATCH_ROOT_CAP; i++) {
            NSString *r = [NSString stringWithUTF8String:w->roots[i]];
            if (r) [want removeObject:r];
        }
        for (NSString *path in w->sub_src.allKeys) {
            if ([want containsObject:path]) continue;
            dispatch_source_cancel(w->sub_src[path]);
            [w->sub_src removeObjectForKey:path];
        }
        for (NSString *path in want) {
            if (!w->sub_src[path]) watch_arm_subdir(w, path);
        }
    }
}

// A write to a root directory means an entry was added, removed or renamed. A root that is itself
// deleted or renamed loses its watch; ~/Applications then falls back to the $HOME watch.
static bool watch_arm_root(WatchState *w, uint32_t ix) {
    if (ix >= WATCH_ROOT_CAP || w->root_src[ix] || !watch_is_dir(w->roots[ix])) return false;
    const unsigned long mask = DISPATCH_VNODE_WRITE | DISPATCH_VNODE_DELETE | DISPATCH_VNODE_RENAME |
                               DISPATCH_VNODE_REVOKE;
    dispatch_source_t src = watch_vnode_source(w, w->roots[ix], mask);
    if (!src) return false;
    dispatch_source_set_event_handler(src, ^{
        if (atomic_load(&w->shutdown)) return;
        unsigned long got = dispatch_source_get_data(src);
        if (got & (DISPATCH_VNODE_DELETE | DISPATCH_VNODE_RENAME | DISPATCH_VNODE_REVOKE)) {
            if (w->root_src[ix] == src) watch_cancel(&w->root_src[ix]);
            if (ix == WATCH_HOME_APPS_IX) watch_sync_home_apps(w);
        }
        watch_sync_subdirs(w);
        arm_apps_timer(w);
    });
    dispatch_resume(src);
    w->root_src[ix] = src;
    return true;
}

static void watch_setup_home_vnode(WatchState *w) {
    if (w->home_src || w->home[0] == '\0') return;
    dispatch_source_t src = watch_vnode_source(
        w, w->home, DISPATCH_VNODE_WRITE | DISPATCH_VNODE_RENAME | DISPATCH_VNODE_DELETE
    );
    if (!src) return;
    dispatch_source_set_event_handler(src, ^{
        if (atomic_load(&w->shutdown)) return;
        watch_sync_home_apps(w);
    });
    dispatch_resume(src);
    w->home_src = src;
}

// Exactly one of the two is live: the ~/Applications root watch when the folder exists, otherwise
// the $HOME watch that waits for it to appear.
static void watch_sync_home_apps(WatchState *w) {
    if (atomic_load(&w->shutdown) || w->root_src[WATCH_HOME_APPS_IX]) return;
    if (watch_arm_root(w, WATCH_HOME_APPS_IX)) {
        watch_cancel(&w->home_src);
        watch_sync_subdirs(w);
        arm_apps_timer(w);
        return;
    }
    watch_setup_home_vnode(w);
}

static void watch_setup(WatchState *w) {
    if (atomic_load(&w->shutdown)) return;
    for (uint32_t i = 0; i < WATCH_HOME_APPS_IX; i++) (void)watch_arm_root(w, i);
    if (!watch_arm_root(w, WATCH_HOME_APPS_IX)) watch_setup_home_vnode(w);
    w->sub_src = [NSMutableDictionary dictionary];
    watch_sync_subdirs(w);
    // Publish a first catalog immediately so the panel never waits for the first filesystem event.
    atomic_store(&w->apps_dirty, true);
    watch_kick_apps_scan(w);
}

// The struct is calloc'd, so its ARC-managed queue fields are released by hand before free.
static void watch_free(WatchState *w) {
    w->watch_q = nil;
    w->apps_scan_q = nil;
    w->sub_src = nil;
    pthread_mutex_destroy(&w->pend_mu);
    free(w->apps_tsv);
    free(w->apps_scratch);
    free(w);
}

// -----------------------------------------------------------------------------
// C entry points (shell_mac.m exports them as the blood_mac_watch_* ABI)
// -----------------------------------------------------------------------------

uint64_t gui2_watch_start(
    void *ctx, Gui2AsyncNotifyCb notify, Gui2IconPathCb evict, Gui2IconWipeCb wipe,
    const uint8_t *home, uint64_t home_len,
    const uint8_t *custom_root, uint64_t root_len,
    const uint8_t *cache_path, uint64_t cache_len,
    bool headless
) {
    // The file index root no longer has a watcher: File Search refreshes it on entry.
    (void)custom_root;
    (void)root_len;
    if (headless || !notify) return 0;
    if (home_len == 0 || home_len >= PATH_MAX) return 0;
    if (cache_len >= sizeof(((WatchState *)0)->cache)) return 0;

    WatchState *w = calloc(1, sizeof(WatchState));
    if (!w) return 0;
    w->ctx = ctx;
    w->notify = notify;
    w->evict = evict;
    w->wipe = wipe;
    if (!watch_copy_path(w->home, home, home_len) ||
        (cache_len > 0 && !watch_copy_path(w->cache, cache_path, cache_len))) {
        free(w);
        return 0;
    }
    watch_fill_roots(w);
    pthread_mutex_init(&w->pend_mu, NULL);
    atomic_init(&w->shutdown, false);
    atomic_init(&w->apps_dirty, false);
    atomic_init(&w->apps_inflight, false);
    atomic_init(&w->apps_wake_pending, false);
    atomic_init(&w->apps_ignore_cache, false);
    atomic_init(&w->apps_wipe_pending, false);
    w->apps_tsv = malloc(WATCH_APPS_TSV_CAP);
    w->apps_scratch = malloc(WATCH_APPS_TSV_CAP);
    w->watch_q = g2_serial_queue("com.kitlangton.switchblade.watch", QOS_CLASS_UTILITY);
    w->apps_scan_q = g2_serial_queue("com.kitlangton.switchblade.apps-scan", QOS_CLASS_UTILITY);
    if (!w->apps_tsv || !w->apps_scratch || !w->watch_q || !w->apps_scan_q) {
        watch_free(w);
        return 0;
    }

    pthread_mutex_lock(&g_watch_mu);
    if (g_watch) {
        pthread_mutex_unlock(&g_watch_mu);
        watch_free(w);
        return 1;
    }
    g_watch = w;
    pthread_mutex_unlock(&g_watch_mu);

    dispatch_async(w->watch_q, ^{
        watch_setup(w);
    });
    return 1;
}

// Safe to call from blood_ui_close before the shell frees anything: every timer and vnode source is
// torn down on watch_q, and the serial scan queue is drained before the state is freed.
uint64_t switchblade_mac_watch_stop(uint64_t host) {
    (void)host;
    pthread_mutex_lock(&g_watch_mu);
    WatchState *w = g_watch;
    g_watch = NULL;
    pthread_mutex_unlock(&g_watch_mu);
    if (!w) return 0;
    atomic_store(&w->shutdown, true);

    dispatch_sync(w->watch_q, ^{
        for (uint32_t i = 0; i < WATCH_ROOT_CAP; i++) watch_cancel(&w->root_src[i]);
        watch_cancel(&w->home_src);
        watch_cancel(&w->apps_timer);
        for (NSString *path in w->sub_src.allKeys) dispatch_source_cancel(w->sub_src[path]);
        [w->sub_src removeAllObjects];
    });
    // The scanner may still hold the state; this also drains any block queued behind it.
    dispatch_sync(w->apps_scan_q, ^{});
    // Cancel handlers (descriptor closes) were queued on watch_q by the cancels above.
    dispatch_sync(w->watch_q, ^{});

    pthread_mutex_lock(&w->pend_mu);
    WatchPaths changed = w->changed;
    memset(&w->changed, 0, sizeof(w->changed));
    pthread_mutex_unlock(&w->pend_mu);
    watch_paths_free(&changed);
    watch_free(w);
    return 1;
}

uint64_t switchblade_mac_apps_request_rescan(uint64_t host, uint64_t discard_cache) {
    if (!switchblade_desktop_live_host(host)) return 0;
    WatchState *w = g_watch;
    if (!w || atomic_load(&w->shutdown)) return 0;
    if (discard_cache) {
        atomic_store(&w->apps_ignore_cache, true);
        atomic_store(&w->apps_wipe_pending, true);
    }
    atomic_store(&w->apps_dirty, true);
    dispatch_async(w->watch_q, ^{
        watch_kick_apps_scan(w);
    });
    return 1;
}

// Main thread: copies the latest catalog snapshot and evicts the icons of just the changed .app
// bundles (or the whole atlas after a discarded cache), so untouched icons never flash.
uint64_t switchblade_mac_watch_drain_apps(uint64_t host, uint8_t *buf, uint64_t cap) {
    if (!switchblade_desktop_live_host(host)) return 0;
    WatchState *w = g_watch;
    if (!w || !buf || cap == 0) return 0;
    // Clear the wake latch before reading: a scan that publishes after this point must notify again.
    atomic_store(&w->apps_wake_pending, false);
    if (atomic_exchange(&w->apps_wipe_pending, false) && w->wipe) w->wipe(w->ctx);

    WatchPaths changed;
    memset(&changed, 0, sizeof(changed));
    uint64_t n = 0;
    pthread_mutex_lock(&w->pend_mu);
    n = (w->apps_len < cap) ? w->apps_len : cap;
    while (n > 0 && w->apps_tsv[n - 1] != '\n') n--;
    if (n) memcpy(buf, w->apps_tsv, (size_t)n);
    w->apps_len = 0;
    changed = w->changed;
    memset(&w->changed, 0, sizeof(w->changed));
    pthread_mutex_unlock(&w->pend_mu);

    if (w->evict) {
        for (uint32_t i = 0; i < changed.len; i++) {
            w->evict(w->ctx, (const uint8_t *)changed.items[i], (uint32_t)strlen(changed.items[i]));
        }
    }
    watch_paths_free(&changed);
    return n;
}

// macOS keeps no file delta: the Blood index refreshes with a full walk on File Search entry and on
// Reindex. The export stays so the shared host ABI is unchanged; it never has rows to hand out.
uint64_t switchblade_mac_watch_drain_files(uint64_t host, uint8_t *buf, uint64_t cap) {
    (void)host;
    (void)buf;
    (void)cap;
    return 0;
}
