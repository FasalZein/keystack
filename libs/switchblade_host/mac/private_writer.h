#pragma once
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include "switchblade_mac_util.h"
#include "../private_commit_posix.h"

static inline bool sb_mac_flush_private(int fd) {
    if (fcntl(fd, F_FULLFSYNC) == 0) return true;
    // Fall back only for unsupported volumes, never mask a real flush error.
    return (errno == ENOTSUP || errno == EINVAL || errno == ENOTTY) &&
           (fsync(fd) == 0 || errno == ENOTSUP || errno == EINVAL);
}

static inline uint64_t sb_mac_write_private(const uint8_t *path, uint64_t path_len, const uint8_t *data, uint64_t data_len, bool durable, bool exclusive, const uint8_t *expected, size_t expected_len) {
    char dst[PATH_MAX];
    if (!g2_copy_nul_bytes(dst, sizeof(dst), path, path_len)) return 0;
    @autoreleasepool {
        NSString *full = g2_ns_from_utf8(path, path_len);
        if (full.length == 0) return 0;
        NSString *dir = [full stringByDeletingLastPathComponent];
        if (dir.length > 0) {
            NSFileManager *fm = [NSFileManager defaultManager];
            BOOL dir_existed = [fm fileExistsAtPath:dir];
            NSError *err = nil;
            [fm createDirectoryAtPath:dir
          withIntermediateDirectories:YES
                           attributes:@{ NSFilePosixPermissions: @(0700) }
                                error:&err];
            if (!dir_existed) chmod(dir.fileSystemRepresentation, 0700);
        }
        char tmp[PATH_MAX + 32];
        int fd = -1;
        for (int attempt = 0; attempt < 4; attempt++) {
            int tn = snprintf(tmp, sizeof(tmp), "%s.tmp.%d.%08x", dst, (int)getpid(), arc4random());
            if (tn <= 0 || (size_t)tn >= sizeof(tmp)) return 0;
            fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
            if (fd >= 0 || errno != EEXIST) break;
        }
        if (fd < 0) return 0;
        int parent = durable ? open(dir.length ? dir.fileSystemRepresentation : ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC) : -1;
        return sb_finish_private(fd, parent, tmp, dst, data, data_len, durable ? sb_mac_flush_private : NULL, exclusive, expected, expected_len);
    }
}

static inline uint64_t sb_mac_replace_private(const uint8_t *path, uint64_t path_len, const uint8_t *data, uint64_t data_len, bool durable) {
    return sb_mac_write_private(path, path_len, data, data_len, durable, false, NULL, 0);
}
