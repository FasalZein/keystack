#include <stdlib.h>

// Convert ISO-8859-1 (ICCCM X11 STRING) bytes to UTF-8 into dst[0..max_out], never splitting a
// 2-byte sequence. Sets *out_truncated when any input byte does not fit in max_out.
static size_t clip_latin1_to_utf8(const uint8_t *src, size_t src_len,
                                  uint8_t *dst, size_t max_out, bool *out_truncated) {
    size_t o = 0;
    bool trunc = false;
    for (size_t i = 0; i < src_len; i++) {
        uint8_t b = src[i];
        if (b < 0x80u) {
            if (o >= max_out) { trunc = true; break; }
            dst[o++] = b;
        } else {
            if (max_out - o < 2u) { trunc = true; break; }
            dst[o++] = (uint8_t)(0xC0u | (b >> 6));
            dst[o++] = (uint8_t)(0x80u | (b & 0x3Fu));
        }
    }
    if (out_truncated) *out_truncated = trunc;
    return o;
}

// Read up to cap - 1 UTF-8 bytes (always NUL-terminated). Reads into a cap + 1 scratch buffer
// (one sentinel byte past cap - 1 plus NUL) so exact-fit clips are distinguished from truncation.
static uint64_t linux_read_clipboard_text_ex(uint8_t *buf, uint64_t cap,
                                          bool *out_empty_ok, bool *out_truncated, bool *files) {
    if (files) *files = false;
    if (out_empty_ok) *out_empty_ok = false;
    if (out_truncated) *out_truncated = false;
    if (!buf || cap < 2u || cap > (uint64_t)(SIZE_MAX - 1u)) return 0;
    ClipBackend be = pick_clip_read_backend();
    if (be == CLIP_BACKEND_NONE) return 0;
    ClipTypesSnap snap = linux_clipboard_inspect(be);
    if (!snap.valid || snap.concealed) return 0;
    if (files && snap.files) strcpy(snap.text_type, "text/uri-list");
    else if (!snap.has_text || !snap.text_type[0]) return 0;

    char *argv_wl[] = { (char *)"wl-paste", (char *)"--no-newline", (char *)"--type", snap.text_type, NULL };
    char *argv_xc[] = { (char *)"xclip", (char *)"-o", (char *)"-selection", (char *)"clipboard", (char *)"-t", snap.text_type, NULL };
    char *const *argv = (be == CLIP_BACKEND_WL) ? argv_wl : argv_xc;

    size_t max_out = (size_t)cap - 1u;
    size_t raw_cap = (size_t)cap + 1u;
    uint8_t *raw = (uint8_t *)malloc(raw_cap);
    if (!raw) return 0;

    Gui2LinuxChildOpts opts = { .timeout_ms = 150, .merge_stderr = false, .drain_to_eof = false };
    int code = 127;
    size_t got = gui2_linux_run_child((char *const *)argv, &opts, (char *)raw, raw_cap, &code);
    if (code == 124 || (code != 0 && got + 1u < raw_cap)) { explicit_bzero(raw, raw_cap); free(raw); return 0; }
    // TOCTOU guard: a password manager may have republished a concealed clip inside the 120 ms
    // inspect window. Re-read TARGETS now and discard the bytes rather than record a secret.
    g_clip_snap.until_ns = 0;
    ClipTypesSnap after = linux_clipboard_inspect(be);
    if (!after.valid || after.concealed) { explicit_bzero(raw, raw_cap); free(raw); return 0; }

    if (files && snap.files) {
        if (!after.files) { explicit_bzero(raw, raw_cap); free(raw); return 0; }
        size_t decoded = !code && got <= max_out ? clip_uri_decode(raw, got) : 0;
        if (decoded) {
            memcpy(buf, raw, decoded);
            buf[decoded] = 0;
            *files = true;
        }
        explicit_bzero(raw, raw_cap); free(raw);
        if (decoded) return decoded;
        // Never turn a remote or virtual URI into a local path. Recheck concealment on fallback.
        if (after.has_text) return linux_read_clipboard_text_ex(buf, cap, out_empty_ok, out_truncated, NULL);
        if (out_empty_ok) *out_empty_ok = true;
        return 0;
    }
    bool raw_trunc = (got > max_out);
    bool truncated = raw_trunc;
    size_t n = 0;
    if (strcmp(snap.text_type, "STRING") == 0) {
        bool conv_trunc = false;
        n = clip_latin1_to_utf8(raw, got, buf, max_out, &conv_trunc);
        truncated = raw_trunc || conv_trunc;
    } else {
        n = gui2_linux_utf8_floor(raw, got, max_out);
        if (n > 0) memcpy(buf, raw, n);
        truncated = raw_trunc || (n < got);
    }
    buf[n] = '\0';
    explicit_bzero(raw, raw_cap); free(raw);
    if (out_truncated) *out_truncated = truncated;
    if (got == 0 && code == 0 && out_empty_ok) *out_empty_ok = true;
    return (uint64_t)n;
}
