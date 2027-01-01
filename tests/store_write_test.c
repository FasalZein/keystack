// macOS: clang -O2 -Wall -Wextra -Werror -x objective-c -fobjc-arc -framework Cocoa -Wl,-dead_strip tests/store_write_test.c -o /tmp/store-test && /tmp/store-test
// Linux: clang -O2 -Wall -Wextra -Werror -ffunction-sections -fdata-sections -Wl,--gc-sections tests/store_write_test.c -o /tmp/store-test && /tmp/store-test
// Include the actual writer: only its translation unit sees the injected syscall failures.
#ifdef __APPLE__
#import <Cocoa/Cocoa.h>
#include <libproc.h>
#include <sys/proc_info.h>
#include "../libs/switchblade_host/mac/switchblade_mac_util.h"
#else
#define _GNU_SOURCE
#include "../libs/gui2/linux/os_linux_internal.h"
#endif
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static enum { OK, OPEN_FILE, OPEN_DIR, SPACE, IO, INTERRUPTED, SHORT, SYNC, CLOSE, RENAME, SYNC_DIR, SYNC_FULL, UNSUPPORTED, INVALID } fault;
static int injected, file_fd, dir_fd;
static char trace[64];
static size_t used;
static void record(char event) {
    assert(used + 1 < sizeof(trace));
    trace[used++] = event;
    trace[used] = 0;
}
static int fail_with(int error) {
    injected++;
    errno = error;
    return -1;
}
static int test_open(const char *path, int flags, ...) {
    if (flags & O_DIRECTORY) {
        if (fault == OPEN_DIR) return fail_with(EACCES);
        return dir_fd = open(path, flags);
    }
    if (fault == OPEN_FILE) return fail_with(ENOSPC);
    return file_fd = open(path, flags, 0600);
}
static ssize_t test_write(int fd, const void *data, size_t len) {
    assert(fd == file_fd);
    record('w');
    if (fault == SPACE) return fail_with(ENOSPC);
    if (fault == IO) return fail_with(EIO);
    if (fault == INTERRUPTED && !injected) return fail_with(EINTR);
    if (fault == SHORT && !injected++) return write(fd, data, len / 2);
    return write(fd, data, len);
}
static int test_sync(int fd) {
    if (fd == dir_fd) {
        struct stat st;
        assert(fstat(fd, &st) == 0 && S_ISDIR(st.st_mode));
        record('d');
        if (fault == SYNC_DIR) return fail_with(EIO);
    } else {
        assert(fd == file_fd);
        record('s');
        if (fault == SYNC) return fail_with(EIO);
        if (fault == SYNC_FULL) return fail_with(ENOSPC);
        if (fault == UNSUPPORTED) return fail_with(ENOTSUP);
        if (fault == INVALID) return fail_with(EINVAL);
    }
    return fsync(fd);
}
#ifdef __APPLE__
static int test_fullsync(int fd, int op) {
    assert(fd == file_fd && op == F_FULLFSYNC);
    record('s');
    if (fault == SYNC) return fail_with(EIO);
    if (fault == SYNC_FULL) return fail_with(ENOSPC);
    if (fault == UNSUPPORTED) return fail_with(ENOTSUP);
    if (fault == INVALID) return fail_with(EINVAL);
    return fcntl(fd, op);
}
#define fcntl test_fullsync
#endif
static int test_close(int fd) {
    int result = close(fd);
    if (fd == file_fd) {
        record('c');
        file_fd = -1;
        if (fault == CLOSE) return fail_with(EIO);
    } else {
        assert(fd == dir_fd);
        dir_fd = -1;
    }
    return result;
}
static int test_rename(const char *from, const char *to) {
    record('r');
    if (fault == RENAME) return fail_with(EIO);
    return rename(from, to);
}
static int no_exchange;
#ifdef __APPLE__
static int test_exchange(const char *from, const char *to, unsigned flags) {
    if (no_exchange && flags == RENAME_SWAP) return fail_with(ENOTSUP);
    return renamex_np(from, to, flags);
}
#define renamex_np test_exchange
#else
static int test_exchange(int a, const char *from, int b, const char *to, unsigned flags) {
    if (no_exchange && flags == RENAME_EXCHANGE) return fail_with(EINVAL);
    return renameat2(a, from, b, to, flags);
}
#define renameat2 test_exchange
#endif
#define open test_open
#define write test_write
#define close test_close
#define fsync test_sync
#define rename test_rename
#ifdef __APPLE__
#include "../libs/switchblade_host/mac/sys_mac.m"
#undef fcntl
#else
#include "../libs/gui2/linux/os_linux.c"
#endif
#undef open
#undef write
#undef close
#undef fsync
#undef rename
#undef renamex_np
#undef renameat2

// A conflict keeps the other writer's bytes and leaves no file of ours behind,
// also on volumes that cannot exchange two files.
static void check_conflicts(void) {
    fault = OK;
    char dir[] = "/tmp/sb-store-XXXXXX", path[128];
    assert(mkdtemp(dir));
    snprintf(path, sizeof(path), "%s/settings", dir);
    for (no_exchange = 0; no_exchange < 2; ++no_exchange) {
        for (int conflict = 0; conflict < 2; ++conflict) {
            FILE *f = fopen(path, "wb");
            assert(f && fputs(conflict ? "theirs" : "before", f) >= 0 && fclose(f) == 0);
            used = 0;
            file_fd = dir_fd = -1;
            uint64_t saved = switchblade_mac_replace_private_if_equal((const uint8_t *)path, strlen(path), (const uint8_t *)"mine!!", 6, (const uint8_t *)"before", 6);
            assert(saved == (uint64_t)!conflict);
            char bytes[8] = {0};
            f = fopen(path, "rb");
            assert(f && fread(bytes, 1, 7, f) == 6 && fclose(f) == 0);
            assert(!strcmp(bytes, conflict ? "theirs" : "mine!!"));
            DIR *d = opendir(dir);
            assert(d);
            for (struct dirent *e; (e = readdir(d)); ) assert(e->d_name[0] == '.' ? !e->d_name[1] || !strcmp(e->d_name, "..") : !strcmp(e->d_name, "settings"));
            closedir(d);
        }
    }
    no_exchange = 0;
    assert(unlink(path) == 0 && rmdir(dir) == 0);
}

// A volume with coarse file times gives no stamp: another write could carry the same time.
static void check_stamp(void) {
    char path[] = "/tmp/sb-stamp-XXXXXX";
    int fd = mkstemp(path);
    assert(fd >= 0);
    uint64_t stamp[5];
    for (int fine = 0; fine < 2; ++fine) {
        struct timespec at[2] = {{1700000000, 0}, {1700000000, fine ? 120000001 : 120000000}};
        assert(futimens(fd, at) == 0 && sb_private_stamp(fd, stamp) == fine);
    }
    assert(sb_private_unchanged(path, (const uint8_t *)stamp, sizeof(stamp)));
    close(fd);
    assert(unlink(path) == 0);
}

static int cache;
static int save(const char *path) {
    static const uint8_t payload[4096] = {1, 2, 3, 4};
    used = injected = 0;
    trace[0] = 0;
    file_fd = dir_fd = -1;
    if (cache) return (int)switchblade_mac_write_cache_file((const uint8_t *)path, strlen(path), payload, sizeof(payload));
    return (int)switchblade_mac_write_private_file((const uint8_t *)path, strlen(path), payload, sizeof(payload));
}
static double now_us(void) {
    struct timespec t;
    assert(clock_gettime(CLOCK_MONOTONIC, &t) == 0);
    return t.tv_sec * 1e6 + t.tv_nsec / 1e3;
}
static int compare(const void *a, const void *b) {
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}
static int check_writer(void) {
    fault = OK;
    char dir[] = "/tmp/sb-store-XXXXXX", path[128];
    assert(mkdtemp(dir));
    snprintf(path, sizeof(path), "%s/settings", dir);
    double timings[101];
    if (!cache) {
        char alias[128];
        snprintf(alias, sizeof(alias), "%s/export.json", dir);
        const uint8_t data[] = "[]";
        file_fd = dir_fd = -1;
        assert(switchblade_mac_create_private_file((const uint8_t *)path, strlen(path), data, 2));
        struct stat original, current;
        assert(!stat(path, &original) && (original.st_mode & 0777) == 0600);
        for (int hard = 0; hard < 2; ++hard) {
            assert((hard ? link(path, alias) : symlink(path, alias)) == 0);
            assert(!switchblade_mac_create_private_file((const uint8_t *)alias, strlen(alias), data, 1));
            assert(!stat(alias, &current) && current.st_ino == original.st_ino && current.st_size == 2);
            assert(!unlink(alias));
        }
        assert(!switchblade_mac_create_private_file((const uint8_t *)path, strlen(path), data, 1));
    }
    assert(save(path));
    for (int i = 0; i < 101; ++i) {
        double start = now_us();
        assert(save(path));
        timings[i] = now_us() - start;
    }
    qsort(timings, 101, sizeof(double), compare);
    printf("%s 4 KiB save: median %.1f us, p95 %.1f us, max %.1f us\n", cache ? "cache" : "durable", timings[50], timings[95], timings[100]);
    int failures = 0;
    for (fault = OK; fault <= INVALID; ++fault) {
        if (cache && (fault == OPEN_DIR || fault == SYNC || fault >= SYNC_DIR)) continue;
        FILE *f = fopen(path, "wb");
        assert(f && fwrite("old", 1, 3, f) == 3 && fclose(f) == 0);
        int result = save(path);
        DIR *d = opendir(dir);
        assert(d);
        struct dirent *e;
        while ((e = readdir(d))) assert(!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") || !strcmp(e->d_name, "settings"));
        closedir(d);
        unsigned char bytes[4097], expected[4096] = {1, 2, 3, 4};
        f = fopen(path, "rb");
        assert(f);
        size_t n = fread(bytes, 1, sizeof(bytes), f);
        assert(!ferror(f) && fclose(f) == 0);
        // Rename commits. A subsequent directory sync failure cannot unpublish the file.
        int published = fault == OK || fault == INTERRUPTED || fault == SHORT || fault == SYNC_DIR || fault == UNSUPPORTED || fault == INVALID;
        int whole = published ? n == sizeof(expected) && !memcmp(bytes, expected, n) : n == 3 && !memcmp(bytes, "old", n);
        // An interrupted or short write goes on where it stopped.
        int again = fault == INTERRUPTED || fault == SHORT;
        if (again) assert(!strncmp(trace, "ww", 2));
        const char *completed = trace + again;
        int ordered = !published || !strcmp(completed, "wscrd") || !strcmp(completed, "wsscrd");
#ifdef __APPLE__
        if (fault == UNSUPPORTED || fault == INVALID) ordered = !strcmp(trace, "wsscrd");
#endif
        struct stat st;
        assert(stat(path, &st) == 0 && (st.st_mode & 0777) == 0600);
        if (cache) ordered = !strchr(trace, 's') && !strchr(trace, 'd') && (!published || !strcmp(completed, "wcr"));
        if (!ordered || !whole || result != published || (fault != OK && !injected) || file_fd >= 0 || dir_fd >= 0) {
            printf("fault %d: trace=%s result=%d injections=%d bytes=%zu\n", fault, trace, result, injected, n);
            ++failures;
        }
    }
    assert(unlink(path) == 0 && rmdir(dir) == 0);
    printf("%d failures\n", failures);
    return failures != 0;
}
int main(void) {
    check_conflicts();
    check_stamp();
    int result = check_writer();
    cache = 1;
    return result | check_writer();
}
