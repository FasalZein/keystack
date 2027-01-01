// Native panel moves and per-monitor work-area offsets.
#define _GNU_SOURCE
#include "shell_linux_internal.h"
#include "../../ui/ui_host_table.h"
#include "xdg-shell-client-protocol.h"
#include <errno.h>
#include <wayland-client.h>

#define BORROW_SHELL(var, host) UI_HOST_BORROW(LinuxShell, var, sb_sh_shell_table(), (host))

bool sb_sh_xcb_move_request(LinuxShell *s, uint32_t direction) {
    xcb_atom_t atom = s->xcb_move_atom;
    if (!atom) return false;
    xcb_client_message_event_t msg = {
        .response_type = XCB_CLIENT_MESSAGE, .format = 32, .window = s->xcb_win, .type = atom,
        .data.data32 = { (uint32_t)s->move_root_x, (uint32_t)s->move_root_y, direction, 1, 1 }
    };
    if (direction == 8) xcb_ungrab_pointer(s->xcb_conn, XCB_CURRENT_TIME);
    xcb_send_event(s->xcb_conn, 0, s->xcb_root,
                   XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT | XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY, (const char *)&msg);
    return xcb_flush(s->xcb_conn) > 0;
}

static bool xcb_panel_origin(LinuxShell *s, int *x, int *y) {
    xcb_translate_coordinates_reply_t *r = xcb_translate_coordinates_reply(s->xcb_conn,
        xcb_translate_coordinates(s->xcb_conn, s->xcb_win, s->xcb_root, 0, 0), NULL);
    if (!r) return false;
    *x = r->dst_x;
    *y = r->dst_y;
    free(r);
    return true;
}

bool sb_sh_display_move(LinuxShell *s) {
    if (!s->move_serial) return false;
    uint32_t serial = s->move_serial;
    s->move_serial = 0;
    if (s->kind == GUI2_LINUX_SURFACE_WAYLAND) {
        if (!s->xdg_top || !s->wl_seat || s->wl_layer_surf) return false;
        xdg_toplevel_move(s->xdg_top, s->wl_seat, serial);
        return wl_display_flush(s->wl_dpy) >= 0 || errno == EAGAIN;
    }
    if (!s->xcb_conn || !s->xcb_win) return false;
    if (!xcb_panel_origin(s, &s->move_start_x, &s->move_start_y)) return false;
    s->xcb_moving = sb_sh_xcb_move_request(s, 8); // _NET_WM_MOVERESIZE_MOVE
    return s->xcb_moving;
}

void sb_sh_xcb_check_drop(LinuxShell *s) {
    // The window manager normally owns the release, not this client.
    xcb_query_pointer_reply_t *p = xcb_query_pointer_reply(s->xcb_conn, xcb_query_pointer(s->xcb_conn, s->xcb_root), NULL);
    s->xcb_moving = p && (p->mask & XCB_BUTTON_MASK_1);
    if (p && !s->xcb_moving) sb_sh_xcb_place(s, true);
    free(p);
}


static bool xcb_position(LinuxShell *s, bool drop, bool reset) {
    uint16_t pw = (uint16_t)lroundf((float)s->w_pt * s->scale);
    uint16_t ph = (uint16_t)lroundf((float)s->h_pt * s->scale);
    int16_t cx = 0, cy = 0;
    int expanded = (int)round(460 * s->scale);
    OsLinMonitor m = sb_sh_xcb_compute_panel_pos(s->xcb_conn, s->xcb_root, s->xcb_win, s->xcb_net_active,
                                                 pw, (uint16_t)expanded, 0, 0, &cx, &cy);
    if (m.w <= 0 || m.h <= 0) return false;
    PanelSpace space = {1, m.w - pw, m.h - expanded};
    if (m.name_atom) {
        xcb_get_atom_name_reply_t *name = xcb_get_atom_name_reply(s->xcb_conn, xcb_get_atom_name(s->xcb_conn, m.name_atom), NULL);
        if (name) space.key = panel_display_key(xcb_get_atom_name_name(name), name->name_len);
        free(name);
    }
    int x, y;
    bool saved = !reset || panel_forget(&s->places, space.key);
    if (drop) {
        if (!xcb_panel_origin(s, &x, &y) || (x == s->move_start_x && y == s->move_start_y)) return false;
        saved = panel_finish(&s->places, space, x - m.x, y - m.y, cx - m.x, cy - m.y, s->base_scale);
    }
    if (panel_restore(&s->places, space, &x, &y)) {
        cx = (int16_t)(m.x + x);
        cy = (int16_t)(m.y + y);
    }
    if (pw >= 16u && ph >= 16u) sb_sh_xcb_set_normal_hints(s->xcb_conn, s->xcb_win, cx, cy, pw, ph, true);
    uint32_t pos[2] = { (uint32_t)(int32_t)cx, (uint32_t)(int32_t)cy };
    xcb_configure_window(s->xcb_conn, s->xcb_win, XCB_CONFIG_WINDOW_X | XCB_CONFIG_WINDOW_Y, pos);
    return xcb_flush(s->xcb_conn) > 0 && saved;
}

void sb_sh_xcb_place(LinuxShell *s, bool drop) {
    (void)xcb_position(s, drop, false);
}

uint64_t switchblade_mac_reset_position(uint64_t host) {
    BORROW_SHELL(s, host);
    if (!s || s->standard || s->headless || s->kind != GUI2_LINUX_SURFACE_XCB) return 0;
    s->xcb_moving = false;
    return xcb_position(s, false, true);
}

uint64_t switchblade_mac_reset_panel_position(uint64_t host) {
    return switchblade_mac_reset_position(host);
}

uint64_t switchblade_mac_should_suppress_blur(uint64_t host) {
    BORROW_SHELL(s, host);
    return s && s->xcb_moving;
}
uint64_t switchblade_mac_panel_places(uint64_t host, const uint8_t *path, uint64_t len, const uint8_t *data, uint64_t n) {
    BORROW_SHELL(s, host);
    if (!s || s->headless || s->standard || s->kind != GUI2_LINUX_SURFACE_XCB) return 0;
    if (!panel_load(&s->places, path, len, data, n)) return 0;
    if (s->visible) sb_sh_xcb_place(s, false);
    return 1;
}

uint64_t switchblade_mac_start_drag(uint64_t host) {
    BORROW_SHELL(s, host);
    return s && !s->standard && !s->headless && s->visible && sb_sh_display_move(s);
}

// The window manager moves the launcher: no lines of our own.
uint64_t switchblade_mac_drag_guides(uint64_t host, uint64_t enabled) {
    (void)host; (void)enabled;
    return 0;
}
