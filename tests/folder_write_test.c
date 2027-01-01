// A write that fails halfway leaves the old file whole and nothing beside it.
// cc -Wall -Wextra tests/folder_write_test.c -o /tmp/folder-write && /tmp/folder-write
// With a folder as argument it works there, for example on a mounted exFAT or FAT32 image.
#ifdef __linux__
#define _GNU_SOURCE
#endif
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/syscall.h>
#endif
static int room = 1 << 30;
static ssize_t small_disk(int fd, const void *data, size_t n) {
    if (room <= 0) { errno = ENOSPC; return -1; }
    if (n > (size_t)room) n = (size_t)room;
    room -= (int)n;
    return write(fd, data, n);
}
static mode_t first_mode;
static ssize_t seen_disk(int fd, const void *data, size_t n) {
    struct stat st;
    if (!first_mode && !fstat(fd, &st)) first_mode = st.st_mode & 0777;
    return small_disk(fd, data, n);
}
#define KS_WRITE seen_disk
// A disk with neither an exclusive rename nor second names, as exFAT is.
static int plain_disk;
#ifdef __APPLE__
static int excl_rename(int a, const char *from, int b, const char *to, unsigned flags) {
    if (plain_disk) { errno = ENOTSUP; return -1; }
    return renameatx_np(a, from, b, to, flags);
}
#define renameatx_np excl_rename
#else
static long excl_rename(long number, int a, const char *from, int b, const char *to, unsigned flags) {
    if (plain_disk) { errno = EINVAL; return -1; }
    return syscall(number, a, from, b, to, flags);
}
#define syscall excl_rename
#endif
static int second_name(int a, const char *from, int b, const char *to, int flags) {
    if (plain_disk) { errno = plain_disk == 1 ? ENOTSUP : EPERM; return -1; }
    return linkat(a, from, b, to, flags);
}
#define linkat second_name
#include "../src/plugins/folder_native.c"

#define B(s) (const uint8_t *)(s), strlen(s)

int main(int argc, char **argv) {
    char dir[1024];
    snprintf(dir, sizeof dir, "%s/ks-folder-XXXXXX", argc > 1 ? argv[1] : "/tmp");
    assert(mkdtemp(dir));
    uint8_t real[8192], out[64];
    int64_t h = folder_native_open(B(dir), strlen(dir), 1, real, sizeof real);
    assert(h >= 0);
    assert(folder_native_put(h, B("a.md"), B("old text"), 0) == 0);
    for (int left = 0; left < 8; left++) {
        room = left;
        assert(folder_native_put(h, B("a.md"), B("new text"), 1) == KS_FULL);
        room = left;
        assert(folder_native_put(h, B("b.md"), B("new text"), 0) == KS_FULL);
    }
    room = 1 << 30;
    char path[1100];
    snprintf(path, sizeof path, "%s/a.md", dir);
    int64_t f = folder_native_open(B(path), strlen(dir), 0, real, sizeof real);
    assert(f >= 0 && folder_native_read(f, out, sizeof out) == 8 && !memcmp(out, "old text", 8));
    assert(folder_native_read(f, out, 8) == KS_TOO_BIG);
    folder_native_close(f);
    // Only a.md: no half file and no temporary one, hidden or not. On exFAT and FAT32 macOS itself keeps "._a.md" beside it.
    DIR *d = opendir(dir);
    int names = 0;
    for (struct dirent *e; (e = readdir(d));) if (strcmp(e->d_name, "._a.md")) names++;
    closedir(d);
    assert(names == 3);
    assert(folder_native_put(h, B("a.md"), B("x"), 0) == KS_EXISTS);
    assert(folder_native_put(h, B("../x"), B("x"), 1) == KS_DENIED);
    // The start of the path must end at a slash: no other folder that begins with the same letters.
    assert(folder_native_open(B(path), strlen(dir) - 1, 0, real, sizeof real) == KS_DENIED);
    // The new file has the rights of the old one before its first byte is written.
    struct stat st;
    bool keeps = !stat(path, &st) && !(st.st_mode & 0111);
    if (keeps) {
        for (int i = 0; i < 3; i++) {
            const mode_t mode = (const mode_t[]){0600, 0640, 0666}[i];
            assert(!chmod(path, mode));
            first_mode = 0;
            assert(folder_native_put(h, B("a.md"), B("secret"), 1) == 0);
            assert(first_mode == mode && !stat(path, &st) && (st.st_mode & 0777) == mode);
        }
#ifdef __APPLE__
        char command[1200];
        snprintf(command, sizeof command, "chmod +a 'guest deny read' '%s'", path);
        assert(!system(command) && folder_native_put(h, B("a.md"), B("secret"), 1) == 0);
        acl_t list = acl_get_file(path, ACL_TYPE_EXTENDED);
        assert(list);
        acl_free(list);
        snprintf(command, sizeof command, "chmod -N '%s'", path);
        assert(!system(command));
#endif
        assert(!chmod(path, 0700) && folder_native_put(h, B("a.md"), B("x"), 1) == KS_DENIED && !chmod(path, 0600));
    } else {
        // Every file shows as a program here: only one that begins like a program is refused.
        assert(folder_native_put(h, B("a.md"), B("#!/bin/sh\n"), 1) == 0);
        assert(folder_native_put(h, B("a.md"), B("x"), 1) == KS_DENIED);
        unlink(path);
        assert(folder_native_put(h, B("a.md"), B("x"), 1) == 0);
    }
    for (plain_disk = 1; plain_disk < 3; plain_disk++) {
        char other[1100];
        snprintf(other, sizeof other, "%s/n.md", dir);
        room = 3;
        assert(folder_native_put(h, B("n.md"), B("new text"), 0) == KS_FULL && access(other, F_OK));
        room = 11;
        assert(folder_native_put(h, B("n.md"), B("new text"), 0) == KS_FULL && access(other, F_OK));
        room = 1 << 30;
        assert(folder_native_put(h, B("n.md"), B("new text"), 0) == 0);
        assert(folder_native_put(h, B("n.md"), B("other"), 0) == KS_EXISTS);
        int64_t n = folder_native_open(B(other), strlen(dir), 0, real, sizeof real);
        assert(n >= 0 && folder_native_read(n, out, sizeof out) == 8 && !memcmp(out, "new text", 8));
        folder_native_close(n);
        assert(folder_native_put(h, B("n.md"), B("changed"), 1) == 0);
        unlink(other);
    }
    // Hidden names count: a folder full of them does not hold the caller.
    assert(folder_native_put(h, B(".one"), B("x"), 0) == 0 && folder_native_put(h, B(".two"), B("x"), 0) == 0);
    uint8_t rows[256];
    assert(folder_native_list(h, 2, rows, sizeof rows) == KS_TOO_BIG);
    assert(folder_native_list(h, 16, rows, sizeof rows) > 0);
    assert(!unlinkat((int)h, ".one", 0) && !unlinkat((int)h, ".two", 0));
    folder_native_close(h);
    unlink(path);
    assert(!rmdir(dir));
    puts("folder write: ok");
}
