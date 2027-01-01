// Explicit unavailable stubs for macOS-only DesktopHost entry points that are capability-gated
// out on Windows (Spotlight screenshot search, Storage scanner, Raycast/Alfred modal import,
// macOS Open-dialog injection, and out-of-process Vision OCR worker).
#include "switchblade_abi.h"

uint64_t switchblade_mac_ocr_worker(const uint8_t *path, uint64_t path_len, uint64_t join_newline) {
    (void)path; (void)path_len; (void)join_newline;
    return 0u;
}

uint64_t switchblade_mac_screenshots_search(uint64_t host, uint64_t seq, const uint8_t *query, uint64_t query_len) {
    (void)host; (void)seq; (void)query; (void)query_len;
    return 0u;
}

uint64_t switchblade_mac_screenshots_read(uint64_t host, uint8_t *buf, uint64_t cap) {
    (void)host; (void)buf; (void)cap;
    return 0u;
}

// Inside Files on Windows (Windows Search index) is not built yet: 0 means unavailable.
uint64_t switchblade_mac_inside_files_search(uint64_t host, uint64_t seq, const uint8_t *predicate, uint64_t predicate_len, const uint8_t *scopes, uint64_t scopes_len) {
    (void)host; (void)seq; (void)predicate; (void)predicate_len; (void)scopes; (void)scopes_len;
    return 0u;
}

uint64_t switchblade_mac_inside_files_read(uint64_t host, uint8_t *buf, uint64_t cap) {
    (void)host; (void)buf; (void)cap;
    return 0u;
}

int64_t switchblade_mac_pick_import(uint64_t host, uint8_t *buf, uint64_t cap) {
    (void)host; (void)buf; (void)cap;
    return -1;
}

uint64_t switchblade_mac_picked_import_name(uint8_t *buf, uint64_t cap) {
    (void)buf; (void)cap;
    return 0;
}

uint64_t switchblade_mac_import_review(uint64_t host, const uint8_t *text, uint64_t len,
                                       uint64_t ready, uint64_t skipped, uint64_t expanding) {
    (void)host; (void)text; (void)len; (void)ready; (void)skipped; (void)expanding;
    return 0u;
}

uint64_t switchblade_mac_open_dialog_status(uint64_t host) {
    (void)host;
    return 0u;
}

uint64_t switchblade_mac_open_dialog_use(uint64_t host, uint64_t expected_seq, const uint8_t *path, uint64_t path_len) {
    (void)host; (void)expected_seq; (void)path; (void)path_len;
    return 0u;
}


uint64_t switchblade_mac_read_summon_hotkey(uint64_t host, uint8_t *buf, uint64_t cap) {
    (void)host; (void)buf; (void)cap;
    return 0u;
}

uint64_t switchblade_mac_read_hotkey_trigger(uint64_t host, uint64_t id, uint8_t *buf, uint64_t cap) {
    (void)host; (void)id; (void)buf; (void)cap;
    return 0u;
}

uint64_t switchblade_mac_clipboard_watch(uint64_t host, uint64_t enabled) {
    (void)host; (void)enabled;
    return 0u;
}

uint64_t switchblade_mac_storage_watch(uint64_t h, uint64_t w) { (void)h;(void)w; return 0; }
uint64_t switchblade_mac_storage_scan(uint64_t host, const uint8_t *path, uint64_t len, uint64_t refresh) {
    (void)host; (void)path; (void)len; (void)refresh;
    return 0u;
}

uint64_t switchblade_mac_storage_rules(const uint8_t *home, uint64_t hlen, const uint8_t *request, uint64_t len, uint8_t *buf, uint64_t cap) {
    (void)home; (void)hlen; (void)request; (void)len; (void)buf; (void)cap; return 0;
}
uint64_t switchblade_mac_storage_read(uint64_t host, uint8_t *buf, uint64_t cap) {
    (void)host; (void)buf; (void)cap;
    return 0u;
}

uint64_t switchblade_mac_storage_trash(uint64_t host, const uint8_t *bytes, uint64_t len) {
    (void)host; (void)bytes; (void)len;
    return 0u;
}

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0602
#endif
#include <windows.h>
#include <wchar.h>
#include <string.h>

static uint64_t win_file_stamp(const BY_HANDLE_FILE_INFORMATION *f) {
    uint64_t key = UINT64_C(14695981039346656037);
    const DWORD facts[] = {f->dwVolumeSerialNumber, f->nFileIndexHigh, f->nFileIndexLow, f->nFileSizeHigh, f->nFileSizeLow,
                           f->ftLastWriteTime.dwHighDateTime, f->ftLastWriteTime.dwLowDateTime, f->dwFileAttributes};
    for (size_t i = 0; i < sizeof(facts) / sizeof(*facts); i++) key = (key ^ facts[i]) * UINT64_C(1099511628211);
    return key;
}

// Prevent inherited destination grants from widening the source's access.
// Fail closed if the source has no usable DACL or its descriptor cannot be read.
static PSECURITY_DESCRIPTOR win_copy_acl(HANDLE input) {
    DWORD size = 0;
    (void)GetKernelObjectSecurity(input, DACL_SECURITY_INFORMATION, NULL, 0, &size);
    if (!size || size > 1024 * 1024) return NULL;
    PSECURITY_DESCRIPTOR sd = LocalAlloc(LPTR, size);
    if (!sd) return NULL;
    BOOL present = FALSE, defaulted = FALSE;
    PACL acl = NULL;
    if (!GetKernelObjectSecurity(input, DACL_SECURITY_INFORMATION, sd, size, &size) ||
        !GetSecurityDescriptorDacl(sd, &present, &acl, &defaulted) || !present || !acl ||
        !SetSecurityDescriptorControl(sd, SE_DACL_PROTECTED, SE_DACL_PROTECTED)) {
        LocalFree(sd);
        return NULL;
    }
    return sd;
}

// Windows Trash is not exposed: shell deletion can fall back to permanent deletion.
uint64_t switchblade_mac_file_change(uint64_t op, const uint8_t *src, uint64_t n,
                                     const uint8_t *dst, uint64_t m, uint64_t expected) {
    WCHAR from[MAX_PATH], to[MAX_PATH];
    if (!src || !n || n >= MAX_PATH || memchr(src, 0, n) || m >= MAX_PATH) return 0;
    int f = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (const char *)src, (int)n, from, MAX_PATH - 1);
    if (f < 4 || from[1] != L':' || (from[2] != L'/' && from[2] != L'\\')) return 0;
    from[f] = 0;
    HANDLE h = CreateFileW(from, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    BY_HANDLE_FILE_INFORMATION info;
    BOOL ok = GetFileInformationByHandle(h, &info) && GetFileType(h) == FILE_TYPE_DISK &&
              !(info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_SYSTEM));
    CloseHandle(h);
    if (!ok) return 0;
    uint64_t id = win_file_stamp(&info);
    if (!op) return id;
    if (!expected || expected != id || !dst || !m || memchr(dst, 0, m)) return 0;
    int t = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (const char *)dst, (int)m, to, MAX_PATH - 1);
    if (t < 4 || to[1] != L':' || (to[2] != L'/' && to[2] != L'\\')) return 0;
    to[t] = 0;
    if (op == 1) return MoveFileExW(from, to, 0) != 0;
    if (op != 2) return 0;
    // Never follow an existing destination link. CREATE_NEW rejects every
    // occupied leaf. Keep the source handle open across validation and copying.
    HANDLE input = CreateFileW(from, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                               FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (input == INVALID_HANDLE_VALUE) return 0;
    BY_HANDLE_FILE_INFORMATION current;
    if (!GetFileInformationByHandle(input, &current) || win_file_stamp(&current) != expected ||
        current.nFileIndexHigh != info.nFileIndexHigh || current.nFileIndexLow != info.nFileIndexLow ||
        (current.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_ENCRYPTED))) {
        CloseHandle(input);
        return 0;
    }
    // A byte-only copy must not silently strip alternate streams, including
    // a downloaded document's Zone.Identifier. Decline when we cannot tell.
    WIN32_FIND_STREAM_DATA stream;
    HANDLE streams = FindFirstStreamW(from, FindStreamInfoStandard, &stream, 0);
    if (streams == INVALID_HANDLE_VALUE) { CloseHandle(input); return 0; }
    BOOL plain = wcscmp(stream.cStreamName, L"::$DATA") == 0 &&
                 !FindNextStreamW(streams, &stream) && GetLastError() == ERROR_HANDLE_EOF;
    FindClose(streams);
    if (!plain) { CloseHandle(input); return 0; }
    WCHAR stage[MAX_PATH];
    int prefix = t;
    while (prefix && to[prefix - 1] != L'/' && to[prefix - 1] != L'\\') prefix--;
    if (!prefix || prefix + 56 >= MAX_PATH) { CloseHandle(input); return 0; }
    memcpy(stage, to, sizeof(WCHAR) * (size_t)prefix);
    PSECURITY_DESCRIPTOR sd = win_copy_acl(input);
    if (!sd) { CloseHandle(input); return 0; }
    SECURITY_ATTRIBUTES sa = { sizeof(sa), sd, FALSE };
    HANDLE output = INVALID_HANDLE_VALUE;
    for (unsigned attempt = 0; attempt < 8; attempt++) {
        if (swprintf(stage + prefix, MAX_PATH - prefix, L".keystack-%08lx-%08lx-%u.tmp",
                     GetCurrentProcessId(), GetTickCount(), attempt) < 0) break;
        output = CreateFileW(stage, GENERIC_WRITE, 0, &sa, CREATE_NEW, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
        if (output != INVALID_HANDLE_VALUE || GetLastError() != ERROR_FILE_EXISTS) break;
    }
    LocalFree(sd);
    if (output == INVALID_HANDLE_VALUE) { CloseHandle(input); return 0; }
    BYTE bytes[65536];
    DWORD count = 0, written = 0;
    while ((ok = ReadFile(input, bytes, sizeof(bytes), &count, NULL)) && count != 0) {
        if (!WriteFile(output, bytes, count, &written, NULL) || written != count) { ok = FALSE; break; }
    }
    if (ok) ok = FlushFileBuffers(output) && GetFileInformationByHandle(input, &current) && win_file_stamp(&current) == expected;
    BY_HANDLE_FILE_INFORMATION created, pending;
    BOOL owned = GetFileInformationByHandle(output, &created);
    CloseHandle(input);
    if (!CloseHandle(output)) ok = FALSE;
    if (!owned) return 0;
    HANDLE check = CreateFileW(stage, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_DELETE,
                               NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (check == INVALID_HANDLE_VALUE) return 0;
    if (!GetFileInformationByHandle(check, &pending) || pending.dwVolumeSerialNumber != created.dwVolumeSerialNumber ||
        pending.nFileIndexHigh != created.nFileIndexHigh || pending.nFileIndexLow != created.nFileIndexLow) {
        CloseHandle(check);
        return 0;
    }
    BOOL published = ok && MoveFileExW(stage, to, 0);
    if (!published) DeleteFileW(stage);
    CloseHandle(check);
    return published;
}

#include <shlwapi.h>
uint64_t switchblade_mac_link_handler(const uint8_t *scheme, uint64_t n, uint8_t *out, uint64_t cap) {
    if (!scheme || !n || n > 64 || !out || cap > INT_MAX) return 0;
    WCHAR key[65], label[512];
    int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (const char *)scheme, (int)n, key, 64);
    if (!size) return 0;
    key[size] = 0;
    DWORD count = 512;
    if (AssocQueryStringW(ASSOCF_IS_PROTOCOL, ASSOCSTR_EXECUTABLE, key, NULL, label, &count) != S_OK || count <= 1) return 0;
    return WideCharToMultiByte(CP_UTF8, 0, label, (int)count - 1, (char *)out, (int)cap, NULL, NULL);
}

uint64_t switchblade_mac_screen_capture(uint64_t host, uint64_t mode, const uint8_t *dir, uint64_t dir_len) {
    (void)host; (void)mode; (void)dir; (void)dir_len;
    return 0u;
}

uint64_t switchblade_mac_screen_capture_read(uint64_t host, uint8_t *buf, uint64_t cap) {
    (void)host; (void)buf; (void)cap;
    return 0u;
}

// System Settings searchTerms lists are macOS only: an empty reply, so only the curated pages show.
uint64_t switchblade_mac_places_read(const uint8_t *paths, uint64_t paths_len, uint8_t *out, uint64_t cap) {
    (void)paths; (void)paths_len; (void)out; (void)cap; return 0;
}

uint64_t switchblade_mac_translate_available(void) {
    return 0u;
}

uint64_t switchblade_mac_translate_request(
    uint64_t host, uint64_t seq,
    const uint8_t *src, uint64_t src_len,
    const uint8_t *dst, uint64_t dst_len,
    const uint8_t *text, uint64_t text_len) {
    (void)host; (void)seq; (void)src; (void)src_len;
    (void)dst; (void)dst_len; (void)text; (void)text_len;
    return 0u;
}

uint64_t switchblade_mac_translate_read(uint64_t host, uint8_t *buf, uint64_t cap) {
    (void)host; (void)buf; (void)cap;
    return 0u;
}
