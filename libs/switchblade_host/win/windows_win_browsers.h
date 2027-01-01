// The browsers Windows knows (Clients\StartMenuInternet), by the program each one starts.
// No Win32 headers, so tests/windows_win_browsers_test.c can compile and run on any host.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <wchar.h>
#include <wctype.h>

#define WB_MAX  64u
#define WB_PATH 1024u

typedef struct {
    wchar_t exe[WB_MAX][WB_PATH];
    size_t  n;
    bool    full;
} WinBrowsers;

static inline bool wb_same(const wchar_t *a, const wchar_t *b, size_t n) {
    for (size_t i = 0u; i < n; i++) {
        if (!a[i] || towlower((wint_t)a[i]) != towlower((wint_t)b[i])) return false;
    }
    return true;
}

static inline size_t wb_name_at(const wchar_t *path) {
    size_t at = 0u;
    for (size_t i = 0u; path[i]; i++) if (path[i] == L'\\' || path[i] == L'/') at = i + 1u;
    return at;
}

// The program of a registered command: what stands in quotes, else everything to the first ".exe".
static inline void wb_add(WinBrowsers *b, const wchar_t *command) {
    while (*command == L' ') command++;
    size_t n = 0u;
    if (*command == L'"') {
        command++;
        while (command[n] && command[n] != L'"') n++;
    } else {
        while (command[n] && !wb_same(command + n, L".exe", 4u)) n++;
        if (command[n]) n += 4u;
    }
    if (n == 0u) return;
    if (b->n >= WB_MAX || n >= WB_PATH) { b->full = true; return; }
    wmemcpy(b->exe[b->n], command, n);
    b->exe[b->n][n] = 0;
    b->n++;
}

// The list is a whole answer. Windows always has at least one browser of its own.
static inline bool wb_known(const WinBrowsers *b) { return b->n > 0u && !b->full; }

// A window belongs to a browser when its program has a browser's name, or stands in or below its folder:
// some register a starter beside the program that owns the windows.
static inline bool wb_owns(const WinBrowsers *b, const wchar_t *exe) {
    size_t name = wb_name_at(exe);
    size_t len = wcslen(exe);
    for (size_t i = 0u; i < b->n; i++) {
        const wchar_t *one = b->exe[i];
        size_t at = wb_name_at(one);
        if (wcslen(one + at) == len - name && wb_same(exe + name, one + at, len - name)) return true;
        if (at > 0u && wb_same(exe, one, at)) return true;
    }
    return false;
}
