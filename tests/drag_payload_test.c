// Pure test of the drag payload shared by the Wayland and X11 drag sources (libs/gui2/linux/drag_out_payload.h).
// Runs on any POSIX system: clang -Wall -Wextra -Werror -Ilibs/gui2/linux tests/drag_payload_test.c -o /tmp/dp && /tmp/dp
// Properties over 2000 generated paths: the text/uri-list line decodes back to the path, holds only URI-safe
// bytes and ends in CRLF; a file list gives one such line per non-empty path. Examples pin the MIME lists and checks.
#define _GNU_SOURCE
#include "drag_out_payload.h"
#include <stdio.h>

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { fails++; fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)

static uint64_t rng = 0x9e3779b97f4a7c15u;
static uint64_t next(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return rng; }

static int hexval(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }

// Decodes one file:// line (without CRLF) into out; -1 when malformed.
static long decode(const char *p, size_t n, char *out) {
    if (n < 7u || memcmp(p, "file://", 7u) != 0) return -1;
    long k = 0;
    for (size_t i = 7u; i < n; i++) {
        unsigned char c = (unsigned char)p[i];
        if (c == '%') {
            if (i + 2u >= n + 0u || hexval(p[i + 1]) < 0 || hexval(p[i + 2]) < 0) return -1;
            out[k++] = (char)(hexval(p[i + 1]) * 16 + hexval(p[i + 2]));
            i += 2u;
        } else if (isalnum(c) || c == '/' || c == '-' || c == '.' || c == '_' || c == '~') {
            out[k++] = (char)c;
        } else {
            return -1;
        }
    }
    return k;
}

static size_t gen_path(char *buf) {
    size_t n = 1u + (size_t)(next() % 60u);
    buf[0] = '/';
    for (size_t i = 1u; i < n; i++) {
        unsigned char c = (unsigned char)(1u + next() % 255u);
        if (c == '\n') c = ' ';
        buf[i] = (char)c;
    }
    buf[n] = '\0';
    return n;
}

int main(void) {
    char path[64], dec[256], list[4 * 64];
    for (int round = 0; round < 2000; round++) {
        size_t n = gen_path(path), m = 0u;
        char *u = sb_drag_payload(SB_DRAG_FILE, path, n, "text/uri-list", &m);
        CHECK(u && m >= 9u && u[m - 2] == '\r' && u[m - 1] == '\n', "file uri ends in CRLF (round %d)", round);
        if (!u) continue;
        long k = decode(u, m - 2u, dec);
        CHECK(k == (long)n && memcmp(dec, path, n) == 0, "file uri decodes back (round %d)", round);
        free(u);
        // A list of 1..4 paths, with an empty line now and then: one URI line per path, in order.
        size_t ln = 0u, count = 1u + (size_t)(next() % 4u);
        char paths[4][64];
        size_t lens[4];
        for (size_t i = 0u; i < count; i++) {
            lens[i] = gen_path(paths[i]);
            memcpy(list + ln, paths[i], lens[i]);
            ln += lens[i];
            if (i + 1u < count) { list[ln++] = '\n'; if (next() % 5u == 0u) list[ln++] = '\n'; }
        }
        u = sb_drag_payload(SB_DRAG_FILES, list, ln, "text/uri-list", &m);
        CHECK(u != NULL, "files payload (round %d)", round);
        if (!u) continue;
        size_t at = 0u, seen = 0u;
        while (at < m) {
            const char *cr = memchr(u + at, '\r', m - at);
            CHECK(cr && (size_t)(cr - u) + 1u < m && cr[1] == '\n', "CRLF lines (round %d)", round);
            if (!cr) break;
            k = decode(u + at, (size_t)(cr - (u + at)), dec);
            CHECK(seen < count && k == (long)lens[seen] && memcmp(dec, paths[seen], lens[seen]) == 0, "line %zu decodes (round %d)", seen, round);
            seen++;
            at = (size_t)(cr - u) + 2u;
        }
        CHECK(seen == count, "one line per path: %zu of %zu (round %d)", seen, count, round);
        free(u);
    }
    // Examples: the MIME lists both sources offer.
    const char *mm[SB_DRAG_MIME_MAX];
    CHECK(sb_drag_mimes(SB_DRAG_TEXT, mm) == 3u && strcmp(mm[0], "text/plain;charset=utf-8") == 0 && strcmp(mm[2], "UTF8_STRING") == 0, "text types");
    CHECK(sb_drag_mimes(SB_DRAG_LINK, mm) == 4u && strcmp(mm[0], "text/uri-list") == 0, "link types");
    CHECK(sb_drag_mimes(SB_DRAG_PICTURE, mm) == 1u && strcmp(mm[0], "image/png") == 0, "picture type");
    CHECK(sb_drag_mimes(SB_DRAG_FILES, mm) == 1u && strcmp(mm[0], "text/uri-list") == 0, "files type");
    CHECK(sb_drag_mimes(0u, mm) == 0u && sb_drag_mimes(6u, mm) == 0u, "unknown kinds offer nothing");
    size_t m = 0u;
    char *t = sb_drag_payload(SB_DRAG_LINK, "https://a.b/c d", 15u, "text/uri-list", &m);
    CHECK(t && m == 17u && memcmp(t, "https://a.b/c d\r\n", 17u) == 0, "link as uri-list keeps the link and adds CRLF");
    free(t);
    t = sb_drag_payload(SB_DRAG_TEXT, "héllo", 6u, "UTF8_STRING", &m);
    CHECK(t && m == 6u && memcmp(t, "héllo", 6u) == 0, "text as is");
    free(t);
    CHECK(sb_drag_payload(SB_DRAG_TEXT, "x", 1u, "text/uri-list", &m) == NULL && m == 0u, "text is no uri-list");
    CHECK(sb_drag_payload(SB_DRAG_FILE, "/tmp", 4u, "text/plain", &m) == NULL, "a file is no text");
    // Checks at drag start.
    char ok_dir[] = "/tmp", rel[] = "tmp", nope[] = "/no/such/path/sb", two[] = "/tmp\n/no/such/path/sb", nul[] = "/tmp\0x";
    char both[] = "/tmp\n/";
    CHECK(sb_drag_check(SB_DRAG_FILE, ok_dir, 4u), "folder drags");
    CHECK(!sb_drag_check(SB_DRAG_FILE, rel, 3u) && !sb_drag_check(SB_DRAG_FILE, nope, strlen(nope)), "relative or missing refused");
    CHECK(!sb_drag_check(SB_DRAG_FILE, nul, 6u), "embedded NUL refused");
    CHECK(sb_drag_check(SB_DRAG_FILES, both, strlen(both)) && strcmp(both, "/tmp\n/") == 0, "file list checked and restored");
    CHECK(!sb_drag_check(SB_DRAG_FILES, two, strlen(two)) && strchr(two, '\n') != NULL, "one missing path refuses the list");
    CHECK(!sb_drag_check(SB_DRAG_PICTURE, ok_dir, 4u), "a folder is no picture");
    CHECK(!sb_drag_check(SB_DRAG_TEXT, ok_dir, 0u) && !sb_drag_check(7u, ok_dir, 4u), "empty or unknown refused");
    if (fails) { fprintf(stderr, "drag_payload_test: %d failed\n", fails); return 1; }
    printf("drag_payload_test: ok (2000 generated paths and lists, 17 examples)\n");
    return 0;
}
