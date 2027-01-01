// Application catalog watcher on synthetic folders only: no FSEvents, nonrecursive vnode roots,
// coalesced wakes, ~/Applications appearing and vanishing, and a clean stop. The scanner is a stub,
// so no real application folder is read and no host window exists.
// scripts/test-watch-mac.sh builds and runs it, and checks the production object has no FSEvents import.
#import <Cocoa/Cocoa.h>
#include <fcntl.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "switchblade_internal.h"
#include "switchblade_mac_util.h"
#include <assert.h>

#define CHECK(cond) do { if (!(cond)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); abort(); } } while (0)

extern const char *g_watch_test_roots[4];
uint64_t switchblade_mac_watch_stop(uint64_t host);
uint64_t switchblade_mac_watch_drain_apps(uint64_t host, uint8_t *buf, uint64_t cap);
uint64_t switchblade_mac_watch_drain_files(uint64_t host, uint8_t *buf, uint64_t cap);

static atomic_int g_scans;
static atomic_int g_notifies;
static dispatch_semaphore_t g_ready;

uint64_t switchblade_desktop_live_host(uint64_t host) { return host; }

// A catalog of a Mac with many apps: above 256 KiB, below the 1 MiB that the app side reads.
#define HOST_APPS_CAP 1048576u
#define MANY_ROWS 5000u
static atomic_bool g_many;

uint64_t gui2_sys_scan_apps_ex(
    const uint8_t *cache_path, uint64_t cache_len, uint64_t ignore_cache,
    uint8_t *buf, uint64_t cap, Gui2AppPathCb changed, void *changed_ctx
) {
    (void)cache_path; (void)cache_len; (void)ignore_cache; (void)changed; (void)changed_ctx;
    atomic_fetch_add(&g_scans, 1);
    if (atomic_load(&g_many)) {
        uint64_t used = 0;
        for (unsigned i = 0; i < MANY_ROWS; i++) {
            char line[192];
            int n = snprintf(line, sizeof(line), "Sample Tool %04u\t/Synthetic/Sample Tool %04u.app\tcom.example.sample%04u\talpha beta gamma delta epsilon zeta eta theta iota kappa\n", i, i, i);
            if (used + (uint64_t)n > cap) break;
            memcpy(buf + used, line, (size_t)n);
            used += (uint64_t)n;
        }
        return used;
    }
    static const char row[] = "Demo\t/Synthetic/Demo.app\n";
    if (cap < sizeof(row) - 1u) return 0;
    memcpy(buf, row, sizeof(row) - 1u);
    return sizeof(row) - 1u;
}

static void on_notify(void *ctx, int32_t menu_a) {
    (void)ctx;
    CHECK(menu_a == SWITCHBLADE_MENU_APPS_READY);
    atomic_fetch_add(&g_notifies, 1);
    dispatch_semaphore_signal(g_ready);
}

static bool wait_ready(int ms) {
    return dispatch_semaphore_wait(g_ready, dispatch_time(DISPATCH_TIME_NOW, (int64_t)ms * (int64_t)NSEC_PER_MSEC)) == 0;
}

// Drains like the main thread does, which re-opens the wake latch for the next scan.
static void drain(void) {
    uint8_t buf[256];
    uint64_t n = switchblade_mac_watch_drain_apps(1u, buf, sizeof(buf));
    CHECK(n == 0 || buf[n - 1] == '\n');
}

static void settle(int ms) { usleep((useconds_t)ms * 1000u); }

static int open_fds(void) {
    int n = 0;
    for (int fd = 0; fd < 4096; fd++) if (fcntl(fd, F_GETFD) != -1) n++;
    return n;
}

static void path_join(char *out, const char *a, const char *b) {
    CHECK(snprintf(out, PATH_MAX, "%s/%s", a, b) < PATH_MAX);
}

static void start(const char *home) {
    CHECK(gui2_watch_start(NULL, on_notify, NULL, NULL, (const uint8_t *)home, strlen(home),
                           (const uint8_t *)home, strlen(home), NULL, 0, false) == 1);
}

static void test_dataless_guard(const char *base) {
    assert(g2_flags_dataless(SF_DATALESS));
    assert(g2_flags_dataless(SF_DATALESS | UF_COMPRESSED));
    assert(!g2_flags_dataless(UF_COMPRESSED));
    assert(!g2_flags_dataless(0u));
    assert(!g2_path_is_dataless(NULL));
    assert(!g2_path_is_dataless(""));
    assert(!g2_path_is_dataless(base));
    assert(!g2_path_bytes_dataless((const uint8_t *)base, strlen(base)));
}

int main(void) {
    @autoreleasepool {
        g_ready = dispatch_semaphore_create(0);
        char tmpl[PATH_MAX];
        const char *tmp = getenv("TMPDIR");
        CHECK(snprintf(tmpl, sizeof(tmpl), "%s/watch-mac-test.XXXXXX", (tmp && tmp[0]) ? tmp : "/tmp") < PATH_MAX);
        char *base_raw = mkdtemp(tmpl);
        CHECK(base_raw);
        char base[PATH_MAX];
        CHECK(realpath(base_raw, base));
        test_dataless_guard(base);
        char apps[PATH_MAX], utils[PATH_MAX], missing[PATH_MAX], home[PATH_MAX], home_apps[PATH_MAX], p[PATH_MAX];
        path_join(apps, base, "Applications");
        path_join(utils, apps, "Utilities");
        path_join(missing, base, "Missing");
        path_join(home, base, "home");
        path_join(home_apps, home, "Applications");
        CHECK(mkdir(apps, 0700) == 0 && mkdir(utils, 0700) == 0 && mkdir(home, 0700) == 0);
        g_watch_test_roots[0] = apps;
        g_watch_test_roots[1] = utils;
        g_watch_test_roots[2] = missing;   // absent roots are skipped, never polled
        g_watch_test_roots[3] = "";

        // Headless hosts and a missing callback never start a watcher.
        CHECK(gui2_watch_start(NULL, on_notify, NULL, NULL, (const uint8_t *)home, strlen(home), NULL, 0, NULL, 0, true) == 0);
        CHECK(gui2_watch_start(NULL, NULL, NULL, NULL, (const uint8_t *)home, strlen(home), NULL, 0, NULL, 0, false) == 0);

        int fds_before = open_fds();
        start(home);
        CHECK(wait_ready(3000));                    // first catalog is published without any event
        CHECK(atomic_load(&g_scans) == 1);
        drain();
        // Watched: Applications, Utilities and $HOME (waiting for ~/Applications).
        CHECK(open_fds() == fds_before + 3);
        // macOS keeps no file delta any more.
        uint8_t fbuf[64];
        CHECK(switchblade_mac_watch_drain_files(1u, fbuf, sizeof(fbuf)) == 0);

        // Idle: nothing changes, nothing scans.
        settle(700);
        CHECK(atomic_load(&g_scans) == 1 && !wait_ready(0));

        // A new bundle in a root wakes one scan.
        path_join(p, apps, "Kestrel.app");
        CHECK(mkdir(p, 0700) == 0);
        CHECK(wait_ready(3000));
        CHECK(atomic_load(&g_scans) == 2);
        drain();

        // The nested Utilities root is watched on its own.
        path_join(p, utils, "Heron.app");
        CHECK(mkdir(p, 0700) == 0);
        CHECK(wait_ready(3000));
        CHECK(atomic_load(&g_scans) == 3);
        drain();

        // A large catalog reaches the app whole: no app is missing after a folder changed.
        atomic_store(&g_many, true);
        path_join(p, utils, "Ibis.app");
        CHECK(mkdir(p, 0700) == 0);
        CHECK(wait_ready(3000));
        uint8_t *many = malloc(HOST_APPS_CAP);
        CHECK(many);
        uint64_t many_len = switchblade_mac_watch_drain_apps(1u, many, HOST_APPS_CAP);
        unsigned many_rows = 0;
        for (uint64_t i = 0; i < many_len; i++) if (many[i] == 0x0a) many_rows++;
        CHECK(many_len > 262144u && many_rows == MANY_ROWS);
        free(many);
        atomic_store(&g_many, false);

        // A burst of 40 changes across two roots coalesces into one trailing scan.
        for (int i = 0; i < 40; i++) {
            char name[64];
            (void)snprintf(name, sizeof(name), "Burst%02d.app", i);
            path_join(p, (i % 2) ? utils : apps, name);
            CHECK(mkdir(p, 0700) == 0);
        }
        CHECK(wait_ready(3000));
        settle(900);
        int burst_scans = atomic_load(&g_scans) - 4;
        CHECK(burst_scans >= 1 && burst_scans <= 2);
        drain();
        int after_burst = atomic_load(&g_scans);
        while (wait_ready(0)) {}

        // Nonrecursive: writes inside an existing bundle do not wake the watcher.
        path_join(p, apps, "Kestrel.app/Contents");
        CHECK(mkdir(p, 0700) == 0);
        path_join(p, apps, "Kestrel.app/Contents/Info.plist");
        int fd = open(p, O_CREAT | O_WRONLY, 0600);
        CHECK(fd >= 0 && write(fd, "x", 1) == 1);
        close(fd);
        settle(800);
        CHECK(atomic_load(&g_scans) == after_burst && !wait_ready(0));

        // ~/Applications appears: the $HOME watch hands over to a root watch and rescans.
        CHECK(mkdir(home_apps, 0700) == 0);
        CHECK(wait_ready(3000));
        drain();
        settle(100);
        CHECK(open_fds() == fds_before + 3);          // $HOME watch closed, ~/Applications open
        int before_late = atomic_load(&g_scans);
        path_join(p, home_apps, "Late.app");
        CHECK(mkdir(p, 0700) == 0);
        CHECK(wait_ready(3000));
        CHECK(atomic_load(&g_scans) == before_late + 1);
        drain();

        // ~/Applications vanishes: rescan, and the $HOME watch waits for it again.
        CHECK(rmdir(p) == 0);
        CHECK(wait_ready(3000));
        drain();
        settle(500);
        while (wait_ready(0)) {}
        CHECK(rmdir(home_apps) == 0);
        CHECK(wait_ready(3000));
        drain();
        settle(100);
        CHECK(open_fds() == fds_before + 3);
        CHECK(mkdir(home_apps, 0700) == 0);
        CHECK(wait_ready(3000));
        drain();

        // Plain subfolders two levels down are watched like the scanner reads them
        // (/Applications/Vendor/Suite/App.app); a third level, a link and a bundle's inside are not.
        char vendor[PATH_MAX], suite[PATH_MAX], deeper[PATH_MAX], outside[PATH_MAX];
        path_join(vendor, apps, "Vendor");
        path_join(suite, vendor, "Suite");
        path_join(deeper, suite, "Deeper");
        path_join(outside, base, "Outside");
        settle(500);
        while (wait_ready(0)) {}
        CHECK(mkdir(vendor, 0700) == 0);
        CHECK(wait_ready(3000));
        drain();
        CHECK(mkdir(suite, 0700) == 0);
        CHECK(wait_ready(3000));
        drain();
        settle(500);
        while (wait_ready(0)) {}
        int before_deep = atomic_load(&g_scans);
        path_join(p, suite, "Deep.app");
        CHECK(mkdir(p, 0700) == 0);
        CHECK(wait_ready(3000));
        CHECK(atomic_load(&g_scans) == before_deep + 1);
        drain();
        CHECK(mkdir(deeper, 0700) == 0);
        CHECK(mkdir(outside, 0700) == 0);
        path_join(p, apps, "Link");
        CHECK(symlink(outside, p) == 0);
        CHECK(wait_ready(3000));
        drain();
        settle(600);
        while (wait_ready(0)) {}
        CHECK(open_fds() == fds_before + 5);          // Vendor and Suite only
        int before_far = atomic_load(&g_scans);
        path_join(p, deeper, "Far.app");
        CHECK(mkdir(p, 0700) == 0);
        path_join(p, outside, "Linked.app");
        CHECK(mkdir(p, 0700) == 0);
        path_join(p, suite, "Deep.app/Contents");
        CHECK(mkdir(p, 0700) == 0);
        settle(800);
        CHECK(atomic_load(&g_scans) == before_far && !wait_ready(0));

        // A renamed vendor folder is followed under its new name, and the old watches close.
        char renamed[PATH_MAX];
        path_join(renamed, apps, "Vendor Renamed");
        CHECK(rename(vendor, renamed) == 0);
        CHECK(wait_ready(3000));
        drain();
        settle(100);
        CHECK(open_fds() == fds_before + 5);
        int before_renamed = atomic_load(&g_scans);
        path_join(p, renamed, "Suite/Next.app");
        CHECK(mkdir(p, 0700) == 0);
        CHECK(wait_ready(3000));
        CHECK(atomic_load(&g_scans) == before_renamed + 1);
        drain();

        // A second start while running is a no-op; stop tears everything down and closes every fd.
        start(home);
        CHECK(switchblade_mac_watch_stop(0) == 1);
        CHECK(switchblade_mac_watch_stop(0) == 0);
        CHECK(open_fds() == fds_before);
        CHECK(switchblade_mac_watch_drain_apps(1u, fbuf, sizeof(fbuf)) == 0);

        // Stop with a debounce armed: no scan or wake after stop.
        start(home);
        CHECK(wait_ready(3000));
        drain();
        path_join(p, apps, "Ibis.app");
        CHECK(mkdir(p, 0700) == 0);
        settle(50);
        CHECK(switchblade_mac_watch_stop(0) == 1);
        int scans_at_stop = atomic_load(&g_scans);
        int notifies_at_stop = atomic_load(&g_notifies);
        settle(800);
        CHECK(atomic_load(&g_scans) == scans_at_stop && atomic_load(&g_notifies) == notifies_at_stop);
        CHECK(open_fds() == fds_before);

        NSError *err = nil;
        CHECK([[NSFileManager defaultManager] removeItemAtPath:[NSString stringWithUTF8String:base] error:&err]);
        printf("watch_mac_test: ok (%d scans)\n", atomic_load(&g_scans));
    }
    return 0;
}
