// Outgoing Wayland drags (wl_data_source): a file or folder, copied text, a link, or a PNG picture.
// shell_linux_display.c defines SB_SH_WL_DRAG_OUT_IMPL before including shell_linux_wayland.h, so the
// one exported entry, sb_sh_wl_drag_out, is compiled once; other includers see only the declaration.
#ifndef SB_WL_DRAG_OUT_H
#define SB_WL_DRAG_OUT_H
#if defined(SB_SH_WL_DRAG_OUT_IMPL) && defined(SB_WL_CLIP_OFFER_SHELL_H)
#include "drag_out_payload.h"

typedef struct SbWlDragOut {
    struct wl_data_source *src;
    uint64_t               kind;
    char                  *what;
    size_t                 len;
} SbWlDragOut;

// One drag at a time; the compositor owns the pointer until it ends.
static SbWlDragOut *g_sb_wl_drag_out = NULL;

static void sb_wl_drag_write_all(int fd, const char *p, size_t n) {
    while (n > 0u) {
        ssize_t w = write(fd, p, n);
        if (w < 0) { if (errno == EINTR) continue; return; }
        p += w;
        n -= (size_t)w;
    }
}

static void sb_wl_drag_send_file_bytes(int fd, const char *path) {
    int in = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (in < 0) return;
    struct stat st;
    if (fstat(in, &st) == 0 && S_ISREG(st.st_mode) && (uint64_t)st.st_size <= SB_DRAG_PICTURE_MAX) {
        char chunk[65536];
        for (;;) {
            ssize_t r = read(in, chunk, sizeof(chunk));
            if (r < 0 && errno == EINTR) continue;
            if (r <= 0) break;
            sb_wl_drag_write_all(fd, chunk, (size_t)r);
        }
    }
    close(in);
}

static void sb_wl_drag_free(SbWlDragOut *d) {
    if (!d) return;
    if (d->src) wl_data_source_destroy(d->src);
    free(d->what);
    if (g_sb_wl_drag_out == d) g_sb_wl_drag_out = NULL;
    free(d);
}

static void sb_wl_drag_target(void *data, struct wl_data_source *src, const char *mime) { (void)data; (void)src; (void)mime; }

static void sb_wl_drag_send(void *data, struct wl_data_source *src, const char *mime, int32_t fd) {
    (void)src;
    SbWlDragOut *d = (SbWlDragOut *)data;
    if (d && mime) {
        if (d->kind == SB_DRAG_PICTURE) {
            if (strcmp(mime, "image/png") == 0) sb_wl_drag_send_file_bytes(fd, d->what);
        } else {
            size_t n = 0u;
            char *bytes = sb_drag_payload(d->kind, d->what, d->len, mime, &n);
            if (bytes) sb_wl_drag_write_all(fd, bytes, n);
            free(bytes);
        }
    }
    close(fd);
}

static void sb_wl_drag_cancelled(void *data, struct wl_data_source *src) { (void)src; sb_wl_drag_free((SbWlDragOut *)data); }
static void sb_wl_drag_dropped(void *data, struct wl_data_source *src) { (void)data; (void)src; }
static void sb_wl_drag_finished(void *data, struct wl_data_source *src) { (void)src; sb_wl_drag_free((SbWlDragOut *)data); }
static void sb_wl_drag_action(void *data, struct wl_data_source *src, uint32_t action) { (void)data; (void)src; (void)action; }

static const struct wl_data_source_listener kSbWlDragOutListener = {
    .target = sb_wl_drag_target,
    .send = sb_wl_drag_send,
    .cancelled = sb_wl_drag_cancelled,
    .dnd_drop_performed = sb_wl_drag_dropped,
    .dnd_finished = sb_wl_drag_finished,
    .action = sb_wl_drag_action,
};

// Starts a drag from the panel surface on the last pointer press; 0 when it cannot (X11, hidden, no
// press, a drag already under way, or a path that is not an existing file, folder or PNG picture).
uint64_t sb_sh_wl_drag_out(LinuxShell *s, uint64_t kind, const uint8_t *what, uint64_t len) {
    if (!s || s->headless || !s->visible || s->kind != GUI2_LINUX_SURFACE_WAYLAND) return 0;
    if (!s->wl_clip || !s->wl_clip->mgr || !s->wl_clip->dev || !s->wl_surf || !s->input_serial) return 0;
    if (!what || len == 0u || len > SB_DRAG_WHAT_MAX || g_sb_wl_drag_out) return 0;
    SbWlDragOut *d = (SbWlDragOut *)calloc(1u, sizeof(SbWlDragOut));
    if (!d) return 0;
    d->kind = kind;
    d->len = (size_t)len;
    d->what = (char *)malloc(d->len + 1u);
    if (!d->what) { free(d); return 0; }
    memcpy(d->what, what, d->len);
    d->what[d->len] = '\0';
    if (!sb_drag_check(kind, d->what, d->len)) { sb_wl_drag_free(d); return 0; }
    d->src = wl_data_device_manager_create_data_source(s->wl_clip->mgr);
    if (!d->src) { sb_wl_drag_free(d); return 0; }
    const char *mimes[SB_DRAG_MIME_MAX];
    size_t nm = sb_drag_mimes(kind, mimes);
    for (size_t i = 0u; i < nm; i++) wl_data_source_offer(d->src, mimes[i]);
    (void)wl_data_source_add_listener(d->src, &kSbWlDragOutListener, d);
    if (wl_proxy_get_version((struct wl_proxy *)d->src) >= WL_DATA_SOURCE_SET_ACTIONS_SINCE_VERSION) {
        wl_data_source_set_actions(d->src, WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY);
    }
    g_sb_wl_drag_out = d;
    wl_data_device_start_drag(s->wl_clip->dev, d->src, s->wl_surf, NULL, s->input_serial);
    (void)wl_display_flush(s->wl_dpy);
    return 1;
}
#endif
#endif
