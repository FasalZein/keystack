// Console model: a short read leaves the remainder for the next reader.
#include <assert.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
typedef unsigned DWORD;
typedef int HANDLE, BOOL;
#define ENABLE_LINE_INPUT 1u
#define ENABLE_ECHO_INPUT 2u
#define STD_INPUT_HANDLE 0
#define KS_KEY_MAX 512
static unsigned pending, mode;
static HANDLE GetStdHandle(int id) { return id; }
static BOOL GetConsoleMode(HANDLE h, DWORD *v) { (void)h; *v = mode; return 1; }
static BOOL SetConsoleMode(HANDLE h, DWORD v) {
    (void)h;
    if (v & ENABLE_ECHO_INPUT) assert(!pending);
    mode = v;
    return 1;
}
static BOOL ReadConsoleA(HANDLE h, char *buf, DWORD cap, DWORD *count, void *unused) {
    (void)h; (void)unused;
    assert(mode == ENABLE_LINE_INPUT);
    *count = pending < cap ? pending : cap;
    for (unsigned i = 0; i < *count; i++, pending--)
        buf[i] = pending == 1 ? '\n' : pending == 2 ? '\r' : 'x';
    return 1;
}
static BOOL FlushConsoleInputBuffer(HANDLE h) { (void)h; pending = 0; return 1; }
#define fprintf(...) ((void)site)
#define fflush(...) ((void)0)
#include "../src/host/key_console.h"
int main(void) {
    for (unsigned n = 510; n < 2049; n++) {
        pending = n + 2;
        mode = ENABLE_ECHO_INPUT;
        char buf[KS_KEY_MAX + 3] = {0};
        size_t got = ks_console_read(buf, sizeof(buf) - 1, "demo.invalid");
        assert(mode == ENABLE_ECHO_INPUT && !pending);
        assert(got == (n <= KS_KEY_MAX ? n + 2 : 0));
    }
}
