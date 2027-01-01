// Local file selections only. Decode in place, never return a partial group.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

static int clip_hex(uint8_t c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

static int clip_local_path(const uint8_t *s, size_t n) {
    if (!n || n > 1023 || s[0] != '/' || (n > 1 && s[1] == '/')) return 0;
    for (size_t i = 0; i < n; i++) {
        if (s[i] < ' ' || s[i] == 127) return 0;
        if (s[i] == '/' && i + 2 < n && s[i+1] == '.' && s[i+2] == '.' &&
            (i + 3 == n || s[i+3] == '/')) return 0;
    }
    return 1;
}

static size_t clip_uri_decode(uint8_t *buf, size_t n) {
    size_t out = 0, count = 0;
    for (size_t i = 0; i < n;) {
        size_t end = i;
        while (end < n && buf[end] != '\n') end++;
        size_t next = end + 1;
        if (end > i && buf[end-1] == '\r') end--;
        if (end == i || buf[i] == '#') { i = next; continue; }
        if (++count > 64 || end - i < 8 || memcmp(buf + i, "file:///", 8)) return 0;
        if (out) buf[out++] = '\n';
        size_t start = out;
        for (i += 7; i < end; i++) {
            uint8_t c = buf[i];
            if (c == '?' || c == '#') return 0;
            if (c == '%') {
                if (end - i < 3) return 0;
                int hi = clip_hex(buf[i+1]), lo = clip_hex(buf[i+2]);
                if (hi < 0 || lo < 0) return 0;
                c = (uint8_t)(hi * 16 + lo);
                i += 2;
            }
            buf[out++] = c;
        }
        if (!clip_local_path(buf + start, out - start)) return 0;
        i = next;
    }
    return out;
}

static size_t clip_uri_encode(const uint8_t *paths, size_t n, uint8_t *buf, size_t cap) {
    static const char hex[] = "0123456789ABCDEF";
    size_t out = 0, count = 0;
    if (!n || n > 65536 || paths[n-1] == '\n') return 0;
    for (size_t i = 0; i < n; i++) {
        size_t end = i;
        while (end < n && paths[end] != '\n') end++;
        if (++count > 64 || !clip_local_path(paths + i, end - i) || cap - out < 9 + 3*(end-i)) return 0;
        memcpy(buf + out, "file://", 7);
        out += 7;
        for (; i < end; i++) {
            unsigned char c = paths[i];
            if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                strchr("/-._~", c)) buf[out++] = c;
            else { buf[out++] = '%'; buf[out++] = hex[c >> 4]; buf[out++] = hex[c & 15]; }
        }
        buf[out++] = '\r'; buf[out++] = '\n';
    }
    return out;
}
