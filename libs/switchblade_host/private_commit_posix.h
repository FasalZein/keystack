#pragma once
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

static inline bool sb_private_matches(const char *path, const uint8_t *bytes, size_t len) {
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW);
    if (fd < 0) return false;
    struct stat st;
    bool ok = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && (uint64_t)st.st_size == len;
    uint8_t buf[8192];
    for (size_t off = 0; ok; ) {
        ssize_t n = read(fd, buf, sizeof(buf));
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) { ok = n == 0 && off == len; break; }
        ok = (size_t)n <= len - off && memcmp(buf, bytes + off, (size_t)n) == 0;
        off += (size_t)n;
    }
    return close(fd) == 0 && ok;
}

static inline bool sb_exchange_private(const char *a, const char *b) {
#ifdef __APPLE__
    return renamex_np(a, b, RENAME_SWAP) == 0;
#else
    return renameat2(AT_FDCWD, a, AT_FDCWD, b, RENAME_EXCHANGE) == 0;
#endif
}

// Which file this thread's last private write left at its path: device, inode, size, time of the last write. Taken from the
// open file before the rename, so it is never the file another program put there a moment later. All 0: no such write.
static _Thread_local uint64_t sb_private_wrote[5];

static inline bool sb_private_stamp(int fd, uint64_t out[5]) {
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) return false;
#ifdef __APPLE__
    struct timespec at = st.st_mtimespec;
#else
    struct timespec at = st.st_mtim;
#endif
    // FAT (2 s), HFS+ (1 s) and exFAT (10 ms) keep coarse times: two writes can carry the same one, so there is no stamp
    // and the file is read and compared.
    if (at.tv_nsec % 1000000 == 0) return false;
    out[0] = (uint64_t)st.st_dev;
    out[1] = (uint64_t)st.st_ino;
    out[2] = (uint64_t)st.st_size;
    out[3] = (uint64_t)at.tv_sec;
    out[4] = (uint64_t)at.tv_nsec;
    return true;
}

static inline uint64_t sb_private_wrote_read(uint8_t *out, uint64_t cap) {
    if (!out || cap < sizeof(sb_private_wrote) || sb_private_wrote[1] == 0) return 0;
    memcpy(out, sb_private_wrote, sizeof(sb_private_wrote));
    return sizeof(sb_private_wrote);
}

// Whether the file at `path` is still the one with this stamp. It is opened, so one that may no longer be read says no.
static inline bool sb_private_unchanged(const char *path, const uint8_t *stamp, uint64_t len) {
    uint64_t now[5];
    if (!stamp || len != sizeof(now)) return false;
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW);
    if (fd < 0) return false;
    bool same = sb_private_stamp(fd, now) && memcmp(now, stamp, sizeof(now)) == 0;
    close(fd);
    return same;
}

// Takes both descriptors. Cache writes pass NULL for flush and -1 for parent.
static inline bool sb_finish_private(int fd, int parent, const char *tmp, const char *dst,
                                     const uint8_t *data, size_t len, bool (*flush)(int), bool exclusive,
                                     const uint8_t *expected, size_t expected_len) {
    bool ok = (!flush || parent >= 0) && fchmod(fd, 0600) == 0;
    uint64_t wrote[5] = { 0 };
    memset(sb_private_wrote, 0, sizeof(sb_private_wrote));
    // One write takes less than 2 GB (macOS refuses more, Linux cuts it short), and a history can be larger.
    for (size_t off = 0; ok && off < len;) {
        size_t part = len - off < ((size_t)1 << 30) ? len - off : (size_t)1 << 30;
        ssize_t n = write(fd, data + off, part);
        if (n < 0 && errno == EINTR) continue;
        ok = n > 0;
        if (ok) off += (size_t)n;
    }
    if (ok && flush) ok = flush(fd);
    if (ok && !sb_private_stamp(fd, wrote)) memset(wrote, 0, sizeof(wrote));
    if (close(fd) != 0) ok = false;
    if (ok && expected) {
        // Compare the file actually displaced, not the one at the path before flushing.
        // On conflict swap back and drop only our own bytes. If a further edit or a failed
        // rollback prevents that, leave both versions on disk.
        bool swapped = sb_exchange_private(tmp, dst);
        bool match = false;
        if (swapped) {
            match = sb_private_matches(tmp, expected, expected_len);
            if (match) unlink(tmp);
            else if (sb_private_matches(dst, data, len) && sb_exchange_private(tmp, dst) &&
                     sb_private_matches(tmp, data, len)) unlink(tmp);
        } else {
            // Some network and FUSE volumes cannot exchange. Compare just before the rename
            // there: an edit in that instant can be lost, but settings stay writable.
            bool unsupported = errno == ENOTSUP || errno == EOPNOTSUPP || errno == EINVAL || errno == ENOSYS;
            match = unsupported && sb_private_matches(dst, expected, expected_len) && rename(tmp, dst) == 0;
            if (!match) unlink(tmp);
        }
        if (parent >= 0) { if (swapped || match) (void)fsync(parent); close(parent); }
        return match;
    }
    // Never follow or replace a pre-existing destination, even a dangling link.
#ifdef __APPLE__
    bool committed = ok && (exclusive ? renamex_np(tmp, dst, RENAME_EXCL) : rename(tmp, dst)) == 0;
#else
    bool committed = ok && (exclusive ? renameat2(AT_FDCWD, tmp, AT_FDCWD, dst, RENAME_NOREPLACE) : rename(tmp, dst)) == 0;
#endif
    if (!committed) unlink(tmp);
    else memcpy(sb_private_wrote, wrote, sizeof(wrote));
    if (parent >= 0) {
        // Rename commits. A failed directory sync must not invite a stale retry.
        if (committed) (void)fsync(parent);
        close(parent);
    }
    return committed;
}
