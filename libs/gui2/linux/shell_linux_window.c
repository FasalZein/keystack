// Standard (full) windows next to the launcher panel: titled, resizable from a minimum size,
// decorated, normally stacked, listed in the taskbar, and never hidden on focus loss.
//
// Window hints follow Blood's Linux host (anomalyco/blood pkg/ui/linux, MIT):
// x11_linux.c (WM_NORMAL_HINTS with PMinSize only, _NET_WM_STATE_FULLSCREEN toggle) and
// wayland_linux.c (xdg_toplevel min size without max size, set/unset_fullscreen, states).
#define _GNU_SOURCE
#include "shell_linux_internal.h"
#include "xdg-shell-client-protocol.h"
#include "xdg-decoration-unstable-v1-client-protocol.h"
#include "shell_linux_wayland_proto.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <wayland-client.h>

void sb_sh_standard_init(LinuxShell *s, const uint8_t *title, uint64_t title_len) {
    s->standard = true;
    s->single_instance = false;
    s->daemon_mode = false;
    s->png_path[0] = '\0';
    size_t n = 0;
    if (title && title_len > 0u) {
        n = title_len < sizeof(s->title) - 1u ? (size_t)title_len : sizeof(s->title) - 1u;
        memcpy(s->title, title, n);
        // Do not cut a UTF-8 sequence in half.
        while (n > 0u && n == sizeof(s->title) - 1u && ((uint8_t)s->title[n - 1u] & 0xC0u) == 0x80u) n--;
        if (n > 0u && n == sizeof(s->title) - 1u && ((uint8_t)s->title[n - 1u] & 0xC0u) == 0xC0u) n--;
    }
    s->title[n] = '\0';
    if (n == 0u) memcpy(s->title, "Keystack", sizeof("Keystack"));
}

void sb_sh_xcb_activate(LinuxShell *s) {
    if (s->xcb_net_active != XCB_ATOM_NONE && s->xcb_root) {
        xcb_client_message_event_t cm = { 0 };
        cm.response_type = XCB_CLIENT_MESSAGE;
        cm.format = 32;
        cm.window = s->xcb_win;
        cm.type = s->xcb_net_active;
        cm.data.data32[0] = 2u; // source indication: pager/launcher
        cm.data.data32[1] = XCB_CURRENT_TIME;
        xcb_send_event(s->xcb_conn, 0, s->xcb_root,
                       XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT | XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY,
                       (const char *)&cm);
    }
    xcb_flush(s->xcb_conn);
}

static xcb_atom_t std_atom(xcb_connection_t *c, const char *name) {
    xcb_intern_atom_reply_t *r = xcb_intern_atom_reply(c, xcb_intern_atom(c, 0, (uint16_t)strlen(name), name), NULL);
    xcb_atom_t a = r ? r->atom : XCB_ATOM_NONE;
    free(r);
    return a;
}

static uint32_t min_px(float min_pt, float scale) {
    float v = min_pt > 0.0f ? min_pt * scale : 1.0f;
    if (!(v >= 1.0f)) v = 1.0f;
    if (v > 32767.0f) v = 32767.0f;
    return (uint32_t)lroundf(v);
}

void sb_sh_xcb_standard_hints(LinuxShell *s) {
    if (!s->xcb_conn || !s->xcb_win) return;
    // ICCCM WM_NORMAL_HINTS: PMinSize (16) only, so the window manager may resize and maximise.
    uint32_t h[18] = { 0 };
    h[0] = 1u << 4;
    h[5] = min_px(s->min_w_pt, s->scale);
    h[6] = min_px(s->min_h_pt, s->scale);
    xcb_change_property(s->xcb_conn, XCB_PROP_MODE_REPLACE, s->xcb_win, XCB_ATOM_WM_NORMAL_HINTS,
                        XCB_ATOM_WM_SIZE_HINTS, 32, 18, h);
}

void sb_sh_xcb_standard_props(LinuxShell *s) {
    xcb_connection_t *c = s->xcb_conn;
    if (!c || !s->xcb_win) return;
    uint32_t len = (uint32_t)strlen(s->title);
    xcb_change_property(c, XCB_PROP_MODE_REPLACE, s->xcb_win, XCB_ATOM_WM_NAME, XCB_ATOM_STRING, 8, len, s->title);
    xcb_atom_t net_wm_name = std_atom(c, "_NET_WM_NAME");
    xcb_atom_t utf8 = std_atom(c, "UTF8_STRING");
    if (net_wm_name != XCB_ATOM_NONE && utf8 != XCB_ATOM_NONE) {
        xcb_change_property(c, XCB_PROP_MODE_REPLACE, s->xcb_win, net_wm_name, utf8, 8, len, s->title);
    }
    // Undo the panel's borderless, always-on-top, taskbar-less dialog hints.
    xcb_atom_t motif = std_atom(c, "_MOTIF_WM_HINTS");
    if (motif != XCB_ATOM_NONE) xcb_delete_property(c, s->xcb_win, motif);
    xcb_atom_t ws = std_atom(c, "_NET_WM_STATE");
    if (ws != XCB_ATOM_NONE) xcb_delete_property(c, s->xcb_win, ws);
    if (s->xcb_kde_blur != XCB_ATOM_NONE) {
        xcb_delete_property(c, s->xcb_win, s->xcb_kde_blur);
        s->xcb_kde_blur = XCB_ATOM_NONE;
    }
    xcb_atom_t wt = std_atom(c, "_NET_WM_WINDOW_TYPE");
    xcb_atom_t wtn = std_atom(c, "_NET_WM_WINDOW_TYPE_NORMAL");
    if (wt != XCB_ATOM_NONE && wtn != XCB_ATOM_NONE) {
        xcb_change_property(c, XCB_PROP_MODE_REPLACE, s->xcb_win, wt, XCB_ATOM_ATOM, 32, 1, &wtn);
    }
    sb_sh_xcb_standard_hints(s);
}

void sb_sh_xcb_standard_configure(LinuxShell *s, const xcb_generic_event_t *ev) {
    const xcb_configure_notify_event_t *cn = (const xcb_configure_notify_event_t *)ev;
    if (cn->window != s->xcb_win || !(s->scale > 0.0f)) return;
    uint32_t w = (uint32_t)lroundf((float)cn->width / s->scale);
    uint32_t h = (uint32_t)lroundf((float)cn->height / s->scale);
    if (w < 1u || h < 1u || (w == s->w_pt && h == s->h_pt)) return;
    s->w_pt = w;
    s->h_pt = h;
    if (s->gpu) gui2_linux_gpu_resize(s->gpu, w, h, s->scale);
    sb_sh_push_ev(s, (HostEvent){ .kind = GUI2_EV_RESIZE, .a = (int32_t)(w * 16u), .b = (int32_t)(h * 16u), .t_ns = sb_sh_mono_ns() });
}

// Panel: fixed size (min == max) titled "Keystack". Standard window: its own title, min size only.
void sb_sh_wl_toplevel_hints(LinuxShell *s, int32_t lw, int32_t lh, bool first) {
    if (!s->xdg_top) return;
    if (s->standard) { sb_sh_wl_standard_toplevel(s); return; }
    if (first) {
        xdg_toplevel_set_title(s->xdg_top, "Keystack");
        xdg_toplevel_set_app_id(s->xdg_top, "keystack");
    }
    // Order min/max so pending state never violates min <= max before the commit.
    SbWlBoundsOrder ord = sb_sh_xdg_bounds_order(s->wl_bounds_w, s->wl_bounds_h, lw, lh);
    if (ord == SB_WL_BOUNDS_MAX_FIRST) {
        xdg_toplevel_set_max_size(s->xdg_top, lw, lh);
        xdg_toplevel_set_min_size(s->xdg_top, lw, lh);
    } else {
        bool relax = ord == SB_WL_BOUNDS_RELAX_MIN;
        xdg_toplevel_set_min_size(s->xdg_top, relax ? 0 : lw, relax ? 0 : lh);
        xdg_toplevel_set_max_size(s->xdg_top, lw, lh);
        if (relax) xdg_toplevel_set_min_size(s->xdg_top, lw, lh);
    }
    s->wl_bounds_w = lw; s->wl_bounds_h = lh;
}

// Standard window: take the compositor's size and window states from xdg_toplevel.configure.
void sb_sh_wl_standard_configure(LinuxShell *s, int32_t w, int32_t h, struct wl_array *states) {
    sb_sh_wl_standard_states(s, states);
    if (w <= 0 || h <= 0) return;
    float ui_sc = s->ui_scale > 0.0f ? s->ui_scale : 1.0f;
    uint32_t lw = (uint32_t)lroundf((float)w / ui_sc);
    uint32_t lh = (uint32_t)lroundf((float)h / ui_sc);
    if (abs(w - (int32_t)lroundf((float)s->w_pt * ui_sc)) <= 1) lw = s->w_pt;
    if (abs(h - (int32_t)lroundf((float)s->h_pt * ui_sc)) <= 1) lh = s->h_pt;
    if (lw == s->w_pt && lh == s->h_pt) return;
    s->w_pt = lw; s->h_pt = lh;
    if (s->wl_viewport) sb_wp_viewport_set_destination(s->wl_viewport, w, h);
    if (s->gpu) gui2_linux_gpu_resize(s->gpu, s->w_pt, s->h_pt, s->scale);
    sb_sh_push_ev(s, (HostEvent){ .kind = GUI2_EV_RESIZE, .a = (int32_t)(s->w_pt * 16u), .b = (int32_t)(s->h_pt * 16u), .t_ns = sb_sh_mono_ns() });
}

bool sb_sh_wl_bind_decoration(LinuxShell *s, struct wl_registry *reg, uint32_t name, const char *iface) {
    if (strcmp(iface, zxdg_decoration_manager_v1_interface.name) != 0) return false;
    if (!s->wl_deco_mgr) s->wl_deco_mgr = wl_registry_bind(reg, name, &zxdg_decoration_manager_v1_interface, 1);
    return true;
}

void sb_sh_wl_destroy_decoration(LinuxShell *s, bool manager_too) {
    if (s->wl_deco) { zxdg_toplevel_decoration_v1_destroy(s->wl_deco); s->wl_deco = NULL; }
    if (manager_too && s->wl_deco_mgr) { zxdg_decoration_manager_v1_destroy(s->wl_deco_mgr); s->wl_deco_mgr = NULL; }
}

void sb_sh_wl_standard_toplevel(LinuxShell *s) {
    if (!s->xdg_top) return;
    // Ask for server-side decorations (title bar, borders) where the compositor offers them.
    if (s->wl_deco_mgr && !s->wl_deco) {
        s->wl_deco = zxdg_decoration_manager_v1_get_toplevel_decoration(s->wl_deco_mgr, s->xdg_top);
        if (s->wl_deco) zxdg_toplevel_decoration_v1_set_mode(s->wl_deco, ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
    }
    xdg_toplevel_set_title(s->xdg_top, s->title);
    xdg_toplevel_set_app_id(s->xdg_top, "keystack");
    float ui = s->ui_scale > 0.0f ? s->ui_scale : 1.0f;
    int32_t mw = s->min_w_pt > 0.0f ? (int32_t)lroundf(s->min_w_pt * ui) : 0;
    int32_t mh = s->min_h_pt > 0.0f ? (int32_t)lroundf(s->min_h_pt * ui) : 0;
    xdg_toplevel_set_min_size(s->xdg_top, mw, mh);
    xdg_toplevel_set_max_size(s->xdg_top, 0, 0);
}

void sb_sh_standard_apply_min(LinuxShell *s) {
    if (!s->standard || s->headless) return;
    if (s->kind == GUI2_LINUX_SURFACE_XCB && s->xcb_conn) {
        sb_sh_xcb_standard_hints(s);
        xcb_flush(s->xcb_conn);
    } else if (s->kind == GUI2_LINUX_SURFACE_WAYLAND && s->xdg_top && s->wl_surf) {
        sb_sh_wl_standard_toplevel(s);
        wl_surface_commit(s->wl_surf);
        if (s->wl_dpy) wl_display_flush(s->wl_dpy);
    }
}

void sb_sh_wl_standard_states(LinuxShell *s, const struct wl_array *states) {
    bool fs = false;
    if (states && states->data) {
        const uint32_t *st = (const uint32_t *)states->data;
        size_t n = states->size / sizeof(uint32_t);
        for (size_t i = 0; i < n; i++) {
            if (st[i] == XDG_TOPLEVEL_STATE_FULLSCREEN) fs = true;
        }
    }
    s->fullscreen = fs;
}

uint64_t sb_sh_standard_toggle_fullscreen(LinuxShell *s) {
    if (!s->standard || !s->visible) return 0;
    if (s->kind == GUI2_LINUX_SURFACE_WAYLAND && s->xdg_top) {
        if (s->fullscreen) xdg_toplevel_unset_fullscreen(s->xdg_top);
        else xdg_toplevel_set_fullscreen(s->xdg_top, NULL);
        if (s->wl_dpy) wl_display_flush(s->wl_dpy);
        return 1;
    }
    if (s->kind == GUI2_LINUX_SURFACE_XCB && s->xcb_conn && s->xcb_win) {
        xcb_atom_t ws = std_atom(s->xcb_conn, "_NET_WM_STATE");
        xcb_atom_t fs = std_atom(s->xcb_conn, "_NET_WM_STATE_FULLSCREEN");
        if (ws == XCB_ATOM_NONE || fs == XCB_ATOM_NONE) return 0;
        xcb_client_message_event_t cm = { 0 };
        cm.response_type = XCB_CLIENT_MESSAGE;
        cm.format = 32;
        cm.window = s->xcb_win;
        cm.type = ws;
        cm.data.data32[0] = 2u; // _NET_WM_STATE_TOGGLE
        cm.data.data32[1] = fs;
        cm.data.data32[3] = 1u; // source: normal application
        xcb_send_event(s->xcb_conn, 0, s->xcb_root,
                       XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT | XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY, (const char *)&cm);
        xcb_flush(s->xcb_conn);
        s->fullscreen = !s->fullscreen;
        return 1;
    }
    return 0;
}
