uint64_t switchblade_mac_write_clipboard_files(uint64_t host, const uint8_t *p, uint64_t len) {
    ClipBackend be = pick_clip_write_backend();
    if (!host || !p || !len || len > 65536 || (be != CLIP_BACKEND_WL && be != CLIP_BACKEND_XCLIP)) return 0;
    size_t cap = 3 * len + 64 * 9;
    uint8_t *uris = malloc(cap);
    if (!uris) return 0;
    size_t n = clip_uri_encode(p, len, uris, cap);
    char *wl[] = { "wl-copy", "--type", "text/uri-list", NULL };
    char *xc[] = { "xclip", "-selection", "clipboard", "-t", "text/uri-list", "-i", NULL };
    bool ok = n && linux_write_clipboard_argv(be == CLIP_BACKEND_WL ? wl : xc, uris, n, 500, NULL);
    free(uris);
    if (ok) {
        g_last_clip_hash = os_lin_fnv1a_bytes(p, len) ^ 1u;
        g_self_text_hash = g_last_clip_hash;
        g_self_write_until_ns = os_lin_mono_ns() + OS_LIN_CLIP_SELF_ECHO_NS;
        g_last_img_hash = g_self_img_hash = 0;
        g_last_clip_oversize = false;
    }
    return ok;
}
