#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

// Scratch and published buffers both hold whole records. Neither carries a NUL.
static inline bool sb_watch_append_record(uint8_t *dst, size_t cap, size_t *used,
                                          char tag, const char *path, size_t len) {
    if (*used > cap || cap - *used < 3 || len > cap - *used - 3) return false;
    uint8_t *p = dst + *used;
    p[0] = (uint8_t)tag;
    p[1] = '\t';
    memcpy(p + 2, path, len);
    p[2 + len] = '\n';
    *used += len + 3;
    return true;
}

// Caller holds the publication lock; cap must fit the three-byte rescan marker.
static inline size_t sb_watch_merge_records(uint8_t *dst, size_t cap, size_t used,
                                            const uint8_t *src, size_t len, bool full) {
    if (full || used > cap || len > cap - used) {
        memcpy(dst, "F\t\n", 3);
        return 3;
    }
    if (len) memcpy(dst + used, src, len);
    return used + len;
}
