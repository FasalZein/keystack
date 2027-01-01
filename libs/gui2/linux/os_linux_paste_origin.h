// Window a plain paste is meant for. Included by os_linux_clip.c after
// os_linux_paste.h. The shell remembers the focused window right before the launcher shows; a
// paste started while the launcher is hidden takes the focused window at that moment instead.
// COSMIC answers only within a 150 ms round trip and reports no activated window while the panel
// is open, and GNOME/KDE Wayland report none at all: there no origin is known and paste keeps its
// focus wait without the check.
#pragma once

static pthread_mutex_t   g_paste_origin_mu = PTHREAD_MUTEX_INITIALIZER;
static OsLinActiveTarget g_paste_origin    = { 0 };
static bool              g_paste_origin_ok = false;

static bool os_lin_paste_origin_query(OsLinActiveTarget *out) {
    memset(out, 0, sizeof(*out));
    const char *wl = getenv("WAYLAND_DISPLAY");
    if (wl && wl[0] && os_lin_is_cosmic_desktop()) return false;
    if (!os_lin_active_target(out)) return false;
    os_lin_trim_clean(out->app_id);
    os_lin_trim_clean(out->app_name);
    return (out->app_id[0] || out->app_name[0]) && !os_lin_target_is_self(out);
}

void os_lin_paste_remember_origin(void) {
    OsLinActiveTarget t;
    bool ok = os_lin_paste_origin_query(&t);
    pthread_mutex_lock(&g_paste_origin_mu);
    g_paste_origin = t;
    g_paste_origin_ok = ok;
    pthread_mutex_unlock(&g_paste_origin_mu);
}

bool os_lin_paste_origin(OsLinActiveTarget *out) {
    if (!out) return false;
    if (os_lin_paste_origin_query(out)) return true;
    pthread_mutex_lock(&g_paste_origin_mu);
    bool ok = g_paste_origin_ok;
    *out = g_paste_origin;
    pthread_mutex_unlock(&g_paste_origin_mu);
    return ok;
}
