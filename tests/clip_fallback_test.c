// Use the production URI/text reader with a deterministic clipboard owner.
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE // explicit_bzero from glibc
#endif
#include <stdbool.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
#if defined(__APPLE__) || defined(_WIN32)
#define explicit_bzero(p, n) ((void)memset((p), 0, (n))) // macOS and Windows have no explicit_bzero
#endif
#include "../libs/gui2/linux/os_linux_clip_files.h"
typedef enum { CLIP_BACKEND_NONE, CLIP_BACKEND_WL, CLIP_BACKEND_XCLIP } ClipBackend;
typedef struct { unsigned timeout_ms; bool merge_stderr, drain_to_eof; } Gui2LinuxChildOpts;
typedef struct { uint64_t until_ns; bool valid, concealed, has_text, files; char text_type[64]; } ClipTypesSnap;
static ClipTypesSnap g_clip_snap;
static unsigned reads;
static const char *uris;
static bool conceal;
static ClipBackend pick_clip_read_backend(void) { return CLIP_BACKEND_WL; }
static ClipTypesSnap linux_clipboard_inspect(ClipBackend be) { (void)be; return g_clip_snap; }
static size_t gui2_linux_run_child(char *const *args, Gui2LinuxChildOpts *opts, char *buf, size_t cap, int *code) {
    (void)opts;
    reads++;
    *code = 0;
    g_clip_snap.concealed = conceal;
    const char *text = !strcmp(args[3], "text/uri-list") ? uris : "plain demo";
    assert(strlen(text) + 1 < cap);
    strcpy(buf, text);
    return strlen(text);
}
static size_t gui2_linux_utf8_floor(uint8_t *buf, size_t got, size_t cap) { (void)buf; (void)cap; return got; }
#include "../libs/gui2/linux/os_linux_clip_read.h"
int main(void) {
    uint8_t buf[128];
    (void)clip_uri_encode;
    bool empty = false, files = false;
    g_clip_snap = (ClipTypesSnap){ .valid = true, .has_text = true, .files = true, .text_type = "text/plain" };
    uris = "sftp://server/demo.txt";
    assert(linux_read_clipboard_text_ex(buf, sizeof(buf), &empty, NULL, &files) == 10);
    assert(!memcmp(buf, "plain demo", 10) && !files && reads == 2);
    g_clip_snap.has_text = false;
    assert(!linux_read_clipboard_text_ex(buf, sizeof(buf), &empty, NULL, &files) && empty && reads == 3);
    g_clip_snap.has_text = true;
    uris = "file:///demo.txt";
    assert(linux_read_clipboard_text_ex(buf, sizeof(buf), &empty, NULL, &files) == 9 && files && reads == 4);
    conceal = true;
    uris = "sftp://server/demo.txt";
    assert(!linux_read_clipboard_text_ex(buf, sizeof(buf), &empty, NULL, &files) && reads == 5);
}
