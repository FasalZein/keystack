typedef struct {
    DWORD pFiles;
    POINT pt;
    BOOL fNC;
    BOOL fWide;
} ClipDropFiles;

_Static_assert(sizeof(ClipDropFiles) == 20, "ClipDropFiles must match Win32 DROPFILES");

#include "clip_drive_path.h"

static size_t clip_drop_paths(const ClipDropFiles *drop, size_t bytes, uint8_t *buf, size_t cap) {
    if (!drop || bytes < sizeof(*drop) || !drop->fWide || drop->pFiles < sizeof(*drop) ||
        drop->pFiles >= bytes || drop->pFiles % sizeof(wchar_t)) return 0;
    const wchar_t *p = (const wchar_t *)((const uint8_t *)drop + drop->pFiles);
    size_t left = (bytes - drop->pFiles) / sizeof(wchar_t), out = 0, count = 0;
    while (left && *p) {
        size_t n = clip_wcsnlen(p, left < 1024 ? left : 1024);
        if (++count > 64 || n >= left || n >= 1024 || !clip_drive_path(p, n)) return 0;
        if (out) buf[out++] = '\n';
        if (out >= cap) return 0;
        int len = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, p, (int)n, (char *)buf + out,
                                      cap - out > 1023 ? 1023 : (int)(cap - out), NULL, NULL);
        if (!len || out + len >= cap) return 0;
        out += len;
        left -= n + 1;
        p += n + 1;
    }
    buf[out] = 0;
    return left ? out : 0;
}
