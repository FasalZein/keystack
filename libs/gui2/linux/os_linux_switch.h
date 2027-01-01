// Switch Window: titles are display data, never command arguments. Only numeric
// client IDs from the current compositor snapshot are used to request actions.
static void wm_x11_title(xcb_connection_t *c, xcb_window_t win, xcb_atom_t name, char out[512]) {
    xcb_get_property_reply_t *r = xcb_get_property_reply(c,
        xcb_get_property(c, 0, win, name, XCB_GET_PROPERTY_TYPE_ANY, 0, 128), NULL);
    if (r && r->format == 8) {
        size_t n = (size_t)xcb_get_property_value_length(r);
        const uint8_t *src = xcb_get_property_value(r);
        if (n == 512) { n--; while (n && (src[n] & 0xc0) == 0x80) n--; }
        for (size_t i = 0; i < n; i++) out[i] = src[i] < ' ' ? ' ' : (char)src[i];
        out[n] = 0;
    }
    free(r);
}

static void wm_x11_send(xcb_connection_t *, xcb_window_t, xcb_window_t, xcb_atom_t,
                        uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);

static bool wm_switch_x11(uint64_t id, uint64_t pid, uint64_t op) {
    int screen = 0;
    xcb_connection_t *c = xcb_connect(NULL, &screen);
    if (!c) return false;
    bool sent = false;
    if (xcb_connection_has_error(c)) goto done;
    xcb_screen_iterator_t it = xcb_setup_roots_iterator(xcb_get_setup(c));
    while (screen-- > 0 && it.rem) xcb_screen_next(&it);
    if (!it.rem) goto done;
    xcb_window_t root = it.data->root;
    uint32_t clients[WM_MAX_CLIENTS];
    uint32_t n = wm_prop32(c, root, wm_atom(c, "_NET_CLIENT_LIST"), clients, WM_MAX_CLIENTS);
    if (!n) n = wm_prop32(c, root, wm_atom(c, "_NET_CLIENT_LIST_STACKING"), clients, WM_MAX_CLIENTS);
    xcb_atom_t prop = wm_atom(c, "_NET_WM_PID");
    for (uint32_t i = 0; i < n; i++) {
        xcb_window_t win = clients[i];
        if (win != id && op != SWITCHBLADE_WIN_OP_QUIT) continue;
        uint32_t owner = 0;
        if (!wm_prop32(c, win, prop, &owner, 1) || owner != pid) continue;
        if (op == SWITCHBLADE_WIN_OP_CLOSE || op == SWITCHBLADE_WIN_OP_QUIT) {
            // Use WM requests, never signal a process named by an untrusted X property.
            wm_x11_send(c, root, win, wm_atom(c, "_NET_CLOSE_WINDOW"), XCB_CURRENT_TIME, 2, 0, 0, 0);
        } else if (op == SWITCHBLADE_WIN_OP_FOCUS || op == SWITCHBLADE_WIN_OP_MINIMIZE) {
            uint32_t states[16];
            uint32_t count = wm_prop32(c, win, wm_atom(c, "_NET_WM_STATE"), states, 16);
            if (op == SWITCHBLADE_WIN_OP_MINIMIZE && !wm_has_atom(states, count, wm_atom(c, "_NET_WM_STATE_HIDDEN"))) {
                wm_x11_send(c, root, win, wm_atom(c, "WM_CHANGE_STATE"), 3, 0, 0, 0, 0);
            } else {
                wm_x11_send(c, root, win, wm_atom(c, "_NET_ACTIVE_WINDOW"), 2, XCB_CURRENT_TIME, 0, 0, 0);
            }
        } else break;
        sent = true;
    }
    sent = sent && xcb_flush(c) > 0 && !xcb_connection_has_error(c);
done:
    xcb_disconnect(c);
    return sent;
}

uint64_t switchblade_mac_windows_action(uint64_t host, uint64_t wid, uint64_t pid, uint64_t op) {
    if (!pid || pid == (uint64_t)getpid() || gui2_linux_shell_is_headless(host)) return 0;
    WmBackend be = wm_backend();
    if (be == WM_X11) return wm_switch_x11(wid, pid, op);
    bool focus = op == SWITCHBLADE_WIN_OP_FOCUS;
    if (!wid || (!focus && op != SWITCHBLADE_WIN_OP_CLOSE)) return 0;
    char cmd[160], reply[512] = {0};
    if (be == WM_SWAY) {
        snprintf(cmd, sizeof(cmd), "[con_id=%" PRIu64 "] %s", wid, focus ? "focus" : "kill");
        if (!wm_sway_request(WM_SWAY_RUN_COMMAND, cmd, reply, sizeof(reply)-1)) return 0;
        return strstr(reply, "\"success\": true") || strstr(reply, "\"success\":true");
    }
    if (be == WM_HYPRLAND) {
        snprintf(cmd, sizeof(cmd), "dispatch %s address:0x%" PRIx64, focus ? "focuswindow" : "closewindow", wid);
        if (!wm_hypr_request(cmd, reply, sizeof(reply)-1)) return 0;
        if (!strncmp(reply, "ok", 2)) return 1;
        snprintf(cmd, sizeof(cmd), "dispatch hl.dsp.%s({ window = \"address:0x%" PRIx64 "\" })",
                 focus ? "focus" : "window.close", wid);
        return wm_hypr_request(cmd, reply, sizeof(reply)-1) && !strncmp(reply, "ok", 2);
    }
    return 0;
}
