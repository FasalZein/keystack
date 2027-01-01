#pragma once
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <sys/resource.h>
#include <sys/stat.h>

typedef struct {
    int previous;
    bool restore;
} G2DatalessGuard;

static inline bool g2_flags_dataless(uint32_t flags) {
    return (flags & SF_DATALESS) != 0;
}

// Disable dataless materialization on the calling thread only so an offloaded
// iCloud or File Provider item fails immediately (EDEADLK) instead of stalling.
// Spawned child processes inherit process scope, not thread scope, so user
// scripts keep the default policy. Pair with g2_dataless_leave on reused threads.
static inline G2DatalessGuard g2_dataless_enter(void) {
    int prev = getiopolicy_np(IOPOL_TYPE_VFS_MATERIALIZE_DATALESS_FILES, IOPOL_SCOPE_THREAD);
    if (prev < 0 || prev == IOPOL_MATERIALIZE_DATALESS_FILES_OFF)
        return (G2DatalessGuard){ .previous = prev, .restore = false };
    if (setiopolicy_np(IOPOL_TYPE_VFS_MATERIALIZE_DATALESS_FILES, IOPOL_SCOPE_THREAD,
                       IOPOL_MATERIALIZE_DATALESS_FILES_OFF) != 0)
        return (G2DatalessGuard){ .previous = prev, .restore = false };
    return (G2DatalessGuard){ .previous = prev, .restore = true };
}

static inline void g2_dataless_leave(G2DatalessGuard guard) {
    if (!guard.restore) return;
    int saved = errno;
    (void)setiopolicy_np(IOPOL_TYPE_VFS_MATERIALIZE_DATALESS_FILES, IOPOL_SCOPE_THREAD, guard.previous);
    errno = saved;
}
