// How a walk opens folders: flags, the path fallback, the pool width and
// the budget of queued folders kept open, from the process file limit.
#pragma once
#include <fcntl.h>
#include <sys/resource.h>
#include <unistd.h>

static const int storage_open_flags = O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC;
// macOS rejects O_NOFOLLOW | O_NOFOLLOW_ANY with EINVAL; O_NOFOLLOW_ANY covers all components.
static const int storage_open_rel_flags = O_RDONLY | O_DIRECTORY | O_NOFOLLOW_ANY | O_CLOEXEC;

// Open a root-relative path without following symlinks in any component,
// chunking at PATH_MAX so deep trees hold at most 2 descriptors per worker.
static int storage_open_rel(int root_fd, const char *rel, size_t len) {
    if (len < PATH_MAX)
        return openat(root_fd, rel, memchr(rel, '/', len) ? storage_open_rel_flags : storage_open_flags);
    int cur = root_fd;
    char chunk[PATH_MAX];
    for (size_t pos = 0; pos < len; ) {
        size_t take = len - pos;
        if (take >= sizeof(chunk)) {
            take = sizeof(chunk) - 1;
            while (take > 0 && rel[pos + take] != '/') take--;
            if (!take) { if (cur != root_fd) close(cur); errno = ENAMETOOLONG; return -1; }
        }
        memcpy(chunk, rel + pos, take);
        chunk[take] = '\0';
        int next = openat(cur, chunk, storage_open_rel_flags);
        int err = errno;
        if (cur != root_fd) close(cur);
        if (next < 0) { errno = err; return -1; }
        cur = next;
        pos += take + (pos + take < len && rel[pos + take] == '/');
    }
    return cur;
}

static unsigned storage_worker_limit(void) {
    // The kernel makes walkers of one volume wait for each other: eight took a
    // fifth off the time of four, and up to seven cores. The Mac stays usable.
    unsigned n = 4u;
    struct rlimit rl;
    if (getrlimit(RLIMIT_NOFILE, &rl) == 0 && rl.rlim_cur != RLIM_INFINITY) {
        // Reserve headroom for the app; each worker holds at most 2 open directory fds.
        uint64_t reserve = rl.rlim_cur > 128 ? 64 : rl.rlim_cur / 2;
        uint64_t avail = rl.rlim_cur > reserve + 2 ? rl.rlim_cur - reserve - 2 : 2;
        unsigned by_fd = (unsigned)MAX(avail / 2, (uint64_t)1);
        if (n > by_fd) n = by_fd;
    }
    return n;
}

// Queued folders kept open, from the process limit: a quarter of what the
// workers and the app leave, so a second walk at once gets the same.
static size_t storage_dir_budget(unsigned workers) {
    struct rlimit rl;
    uint64_t cur = getrlimit(RLIMIT_NOFILE, &rl) == 0 ? rl.rlim_cur : 256;
    if (cur == RLIM_INFINITY) cur = UINT64_MAX;
    uint64_t used = 64 + 2 * (uint64_t)workers;
    return cur > used ? (size_t)MIN((cur - used) / 4, (uint64_t)4096) : 0;
}
