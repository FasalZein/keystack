// What an outgoing drag carries, shared by the Wayland source (wl_drag_out.h) and the X11 XDND source
// (x11_drag_out.h): the kinds, the checks a drag start makes, the MIME types offered per kind and the
// bytes sent for each type. Pure: no display connection; tests/drag_payload_test.c runs it anywhere.
#ifndef SB_DRAG_OUT_PAYLOAD_H
#define SB_DRAG_OUT_PAYLOAD_H
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef O_CLOEXEC
#define O_CLOEXEC 0
#endif

// Kinds as in src/input/clip_drag.blood: 1 text, 2 link, 3 picture file, 4 file or folder, 5 files (one path a line).
enum { SB_DRAG_TEXT = 1, SB_DRAG_LINK = 2, SB_DRAG_PICTURE = 3, SB_DRAG_FILE = 4, SB_DRAG_FILES = 5 };
#define SB_DRAG_PICTURE_MAX (64u * 1024u * 1024u)
#define SB_DRAG_WHAT_MAX (16u * 1024u * 1024u)
#define SB_DRAG_MIME_MAX 4u

// MIME types offered for a kind, best first; returns how many (0 for an unknown kind).
static inline size_t sb_drag_mimes(uint64_t kind, const char *out[SB_DRAG_MIME_MAX]) {
    size_t n = 0u;
    bool files = kind == SB_DRAG_FILE || kind == SB_DRAG_FILES;
    if (kind < SB_DRAG_TEXT || kind > SB_DRAG_FILES) return 0u;
    if (files || kind == SB_DRAG_LINK) out[n++] = "text/uri-list";
    if (kind == SB_DRAG_PICTURE) {
        out[n++] = "image/png";
    } else if (!files) {
        out[n++] = "text/plain;charset=utf-8";
        out[n++] = "text/plain";
        out[n++] = "UTF8_STRING";
    }
    return n;
}

static inline bool sb_drag_path_ok(const char *p, bool dirs) {
    struct stat st;
    if (p[0] != '/' || stat(p, &st) != 0) return false;
    return S_ISREG(st.st_mode) || (dirs && S_ISDIR(st.st_mode));
}

// Checks what a drag of kind would carry: a NUL-terminated copy of len bytes. Paths must exist (files and
// folders; a picture is a regular .png file of at most SB_DRAG_PICTURE_MAX bytes); text has no NUL.
// what is split in place while checking a file list and restored before returning.
static inline bool sb_drag_check(uint64_t kind, char *what, size_t len) {
    if (!what || len == 0u || len > SB_DRAG_WHAT_MAX || kind < SB_DRAG_TEXT || kind > SB_DRAG_FILES) return false;
    if (kind == SB_DRAG_TEXT || kind == SB_DRAG_LINK) return true;
    if (strlen(what) != len) return false;
    if (kind == SB_DRAG_FILE) return sb_drag_path_ok(what, true);
    if (kind == SB_DRAG_PICTURE) {
        struct stat st;
        return sb_drag_path_ok(what, false) && stat(what, &st) == 0 && (uint64_t)st.st_size <= SB_DRAG_PICTURE_MAX &&
               len > 4u && strcasecmp(what + len - 4u, ".png") == 0;
    }
    bool ok = true;
    for (char *p = what; ok && *p; ) {
        char *nl = strchr(p, '\n');
        if (nl) *nl = '\0';
        ok = sb_drag_path_ok(p, true);
        if (nl) *nl = '\n';
        if (!nl) break;
        p = nl + 1;
    }
    return ok;
}

// Appends the file:// URI of an absolute path, percent-encoded, CRLF-terminated (text/uri-list), to buf at *n.
// buf has room for len * 3 + 9 more bytes.
static inline void sb_drag_put_file_uri(char *buf, size_t *n, const char *path, size_t len) {
    static const char hex[] = "0123456789ABCDEF";
    memcpy(buf + *n, "file://", 7u);
    *n += 7u;
    for (size_t i = 0u; i < len; i++) {
        unsigned char c = (unsigned char)path[i];
        if (isalnum(c) || c == '/' || c == '-' || c == '.' || c == '_' || c == '~') {
            buf[(*n)++] = (char)c;
        } else {
            buf[(*n)++] = '%';
            buf[(*n)++] = hex[c >> 4];
            buf[(*n)++] = hex[c & 15u];
        }
    }
    buf[(*n)++] = '\r';
    buf[(*n)++] = '\n';
}

// The bytes sent for mime: malloc'd (free it), *out_len set; NULL when the kind does not offer mime, or for a
// picture (its bytes are the file: sb_drag_read_file). Text kinds send the text as is for every text type.
static inline char *sb_drag_payload(uint64_t kind, const char *what, size_t len, const char *mime, size_t *out_len) {
    *out_len = 0u;
    if (!what || !mime) return NULL;
    bool uri = strcmp(mime, "text/uri-list") == 0;
    bool text = strcmp(mime, "text/plain;charset=utf-8") == 0 || strcmp(mime, "text/plain") == 0 ||
                strcmp(mime, "UTF8_STRING") == 0;
    char *buf = NULL;
    size_t n = 0u;
    if ((kind == SB_DRAG_FILE || kind == SB_DRAG_FILES) && uri) {
        buf = (char *)malloc(len * 3u + 10u);
        if (!buf) return NULL;
        // One URI per line; empty lines are skipped.
        const char *p = what, *end = what + len;
        while (p < end) {
            const char *nl = (kind == SB_DRAG_FILES) ? (const char *)memchr(p, '\n', (size_t)(end - p)) : NULL;
            size_t k = nl ? (size_t)(nl - p) : (size_t)(end - p);
            if (k > 0u) sb_drag_put_file_uri(buf, &n, p, k);
            p += k + 1u;
        }
    } else if (kind == SB_DRAG_LINK && uri) {
        buf = (char *)malloc(len + 2u);
        if (!buf) return NULL;
        memcpy(buf, what, len);
        buf[len] = '\r';
        buf[len + 1u] = '\n';
        n = len + 2u;
    } else if ((kind == SB_DRAG_TEXT || kind == SB_DRAG_LINK) && text) {
        buf = (char *)malloc(len + 1u);
        if (!buf) return NULL;
        memcpy(buf, what, len);
        n = len;
    } else {
        return NULL;
    }
    *out_len = n;
    return buf;
}

// Whole regular file of at most max bytes, malloc'd; NULL when it cannot (link, too big, unreadable).
static inline char *sb_drag_read_file(const char *path, size_t max, size_t *out_len) {
    *out_len = 0u;
    int in = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (in < 0) return NULL;
    struct stat st;
    char *buf = NULL;
    if (fstat(in, &st) == 0 && S_ISREG(st.st_mode) && (uint64_t)st.st_size <= (uint64_t)max) {
        size_t want = (size_t)st.st_size, got = 0u;
        buf = (char *)malloc(want + 1u);
        while (buf && got < want) {
            ssize_t r = read(in, buf + got, want - got);
            if (r < 0 && errno == EINTR) continue;
            if (r <= 0) break;
            got += (size_t)r;
        }
        if (buf && got == want) *out_len = got;
        else { free(buf); buf = NULL; }
    }
    close(in);
    return buf;
}
#endif
