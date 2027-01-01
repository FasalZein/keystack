// Private write of cached favicons: 0600, never the umask.
#pragma once
#import <Foundation/Foundation.h>
#include <errno.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/// The icon folder is ours: made when missing, never a link that stands in its place. Switching encryption on deletes
/// this folder alone and follows no link, so a file written through one would stay.
static inline bool favicon_dir_ours(NSString *dir) {
    struct stat st;
    const char *p = dir.fileSystemRepresentation;
    if (!p) return false;
    if (lstat(p, &st) == 0) return S_ISDIR(st.st_mode);
    return [NSFileManager.defaultManager createDirectoryAtPath:dir withIntermediateDirectories:YES
                                                    attributes:@{ NSFilePosixPermissions: @0700 } error:nil];
}

/// Writes a cached favicon readable by its owner only: a 0600 temp file (mkstemp), then rename.
/// writeToFile:atomically: follows the umask, which leaves the host name world-readable.
static inline void favicon_write_private(NSString *file, NSData *raw) {
    const char *dst = file.fileSystemRepresentation;
    if (!dst) return;
    size_t n = strlen(dst);
    char *tmp = malloc(n + 8);
    if (!tmp) return;
    memcpy(tmp, dst, n);
    memcpy(tmp + n, ".XXXXXX", 8);
    int fd = mkstemp(tmp);
    if (fd < 0) { free(tmp); return; }
    bool ok = fchmod(fd, S_IRUSR | S_IWUSR) == 0;
    const uint8_t *p = raw.bytes;
    size_t left = raw.length;
    while (ok && left > 0) {
        ssize_t w = write(fd, p, left);
        if (w < 0) { if (errno == EINTR) continue; ok = false; break; }
        p += w;
        left -= (size_t)w;
    }
    if (close(fd) != 0) ok = false;
    if (!ok || rename(tmp, dst) != 0) unlink(tmp);
    free(tmp);
}
