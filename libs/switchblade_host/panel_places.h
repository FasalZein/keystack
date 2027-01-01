// Panel-local positions, never desktop coordinates. All offsets start at the
// top left of the work area, with the expanded height reserved even at rest.
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <math.h>

uint64_t switchblade_mac_write_private_file(const uint8_t *, uint64_t, const uint8_t *, uint64_t);

typedef struct { uint32_t key; int free_x, free_y; } PanelSpace;
typedef struct { uint32_t key, x, y; } PanelPlace;
typedef struct {
    PanelPlace entries[16];
    unsigned count;
    uint8_t path[4096]; // empty in demo
    size_t path_len;
} PanelPlaces;

static inline uint32_t panel_display_key(const void *bytes, size_t size) {
    const uint8_t *p = bytes;
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < size; i++) h = (h ^ p[i]) * 16777619u;
    return h ? h : 1;
}

static inline unsigned panel_find(const PanelPlaces *p, uint32_t key) {
    for (unsigned i = 0; i < p->count; i++) if (p->entries[i].key == key) return i;
    return p->count;
}

static inline bool panel_field(const uint8_t **cursor, const uint8_t *end, char sep, uint32_t *out) {
    const uint8_t *s = *cursor;
    uint64_t v = 0;
    while (s < end && *s >= '0' && *s <= '9') {
        v = v * 10 + (*s++ - '0');
        if (v > UINT32_MAX) return false;
    }
    if (s == *cursor || s == end || *s != sep) return false;
    *out = (uint32_t)v;
    *cursor = s + 1;
    return true;
}

// A truncated, malformed or unknown version has no usable positions. Keep the
// destination so a subsequent explicit drag can repair it.
static inline bool panel_load(PanelPlaces *p, const uint8_t *path, uint64_t len, const uint8_t *data, uint64_t n) {
    memset(p, 0, sizeof *p);
    if (len >= sizeof p->path || (len && (!path || memchr(path, 0, len)))) return false;
    if (len) memcpy(p->path, path, len);
    p->path_len = len;
    if (!data || n < 3 || n > 1024 || memcmp(data, "v1\n", 3)) return true;
    const uint8_t *s = data + 3, *end = data + n;
    while (s < end) {
        PanelPlace v;
        if (p->count == 16 || !panel_field(&s, end, '\t', &v.key) || !v.key ||
            !panel_field(&s, end, '\t', &v.x) || !panel_field(&s, end, '\n', &v.y) ||
            v.x > 1000000 || v.y > 1000000 || panel_find(p, v.key) < p->count) {
            p->count = 0;
            break;
        }
        p->entries[p->count++] = v;
    }
    return true;
}

static inline bool panel_save(const PanelPlaces *p) {
    if (!p->path_len) return true;
    char data[1024] = "v1\n";
    size_t n = 3;
    for (unsigned i = 0; i < p->count; i++) {
        PanelPlace v = p->entries[i];
        int written = snprintf(data + n, sizeof data - n, "%u\t%u\t%u\n", v.key, v.x, v.y);
        if (written < 0 || (size_t)written >= sizeof data - n) return false;
        n += (size_t)written;
    }
    return switchblade_mac_write_private_file(p->path, p->path_len, (const uint8_t *)data, n) != 0;
}

static inline uint32_t panel_share(int pos, int room) {
    if (room <= 0 || pos <= 0) return 0;
    return pos >= room ? 1000000u : (uint32_t)round(1000000.0 * pos / room);
}

static inline bool panel_remember(PanelPlaces *p, PanelSpace area, int x, int y) {
    unsigned i = panel_find(p, area.key);
    if (i == 16) {
        memmove(p->entries, p->entries + 1, 15 * sizeof(PanelPlace));
        i--;
    } else if (i == p->count) p->count++;
    p->entries[i] = (PanelPlace){area.key, panel_share(x, area.free_x), panel_share(y, area.free_y)};
    return panel_save(p);
}

static inline bool panel_forget(PanelPlaces *p, uint32_t key) {
    unsigned i = panel_find(p, key);
    if (i == p->count) return true;
    p->entries[i] = p->entries[--p->count];
    return panel_save(p);
}

static inline bool panel_finish(PanelPlaces *p, PanelSpace area, int x, int y, int standard_x, int standard_y, double scale) {
    if (hypot((double)x - standard_x, (double)y - standard_y) <= 12 * scale) return panel_forget(p, area.key);
    return panel_remember(p, area, x, y);
}

static inline bool panel_restore(const PanelPlaces *p, PanelSpace area, int *x, int *y) {
    unsigned i = panel_find(p, area.key);
    if (i == p->count) return false;
    PanelPlace v = p->entries[i];
    *x = (int)round(fmax(0, area.free_x) * v.x / 1000000.0);
    *y = (int)round(fmax(0, area.free_y) * v.y / 1000000.0);
    return true;
}
