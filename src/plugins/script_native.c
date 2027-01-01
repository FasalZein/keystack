// The sibling worker path comes from the loaded image, never argv[0], PATH or a guest.
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <unistd.h>
#include <limits.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#endif

uint64_t ks_script_dir(uint8_t *out, uint64_t cap) {
#ifdef _WIN32
    wchar_t path[32768];
    DWORD n = GetModuleFileNameW(NULL, path, 32768);
    if (!n || n >= 32768 || cap > INT_MAX) return 0;
    while (n && path[n - 1] != L'\\') n--;
    return n ? WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, path, n, (char *)out, (int)cap, NULL, NULL) : 0;
#else
    char path[PATH_MAX];
#ifdef __APPLE__
    char image[PATH_MAX];
    uint32_t size = sizeof image;
    if (_NSGetExecutablePath(image, &size) || !realpath(image, path)) return 0;
#else
    if (!realpath("/proc/self/exe", path)) return 0;
#endif
    const char *last = strrchr(path, '/');
    if (!last || path[0] != '/') return 0;
    size_t len = (size_t)(last - path) + 1;
    if (len > cap) return 0;
    memcpy(out, path, len);
    return len;
#endif
}
