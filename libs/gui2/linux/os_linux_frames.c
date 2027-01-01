// Included by os_linux_wm.c. For layout moves a managed XID alone is not enough:
// verify the owner from the snapshot on the same connection as the request.
static bool wm_layout_owner(xcb_connection_t *c, xcb_window_t win, uint64_t pid) {
    uint32_t actual = 0;
    return pid > 0 && pid != (uint64_t)getpid() &&
           wm_prop32(c, win, wm_atom(c, "_NET_WM_PID"), &actual, 1) == 1 && actual == pid;
}

// A marker on the X client, not its transient frame. Destroying the client
// drops the marker even if the server subsequently reissues the same XID.
uint64_t switchblade_mac_window_project(uint64_t host, uint64_t wid, uint64_t pid, uint64_t stamp, uint64_t op) {
    if (gui2_linux_shell_is_headless(host) || wm_backend() != WM_X11 || !wid || wid > UINT32_MAX || op > 3) return 0;
    int screen = 0;
    xcb_connection_t *c = xcb_connect(NULL, &screen);
    if (!c) return 0;
    uint64_t result = 0;
    if (xcb_connection_has_error(c)) goto done;
    xcb_screen_iterator_t it = xcb_setup_roots_iterator(xcb_get_setup(c));
    for (int i = 0; i < screen && it.rem; i++) xcb_screen_next(&it);
    if (!it.rem) goto done;
    xcb_window_t win = (xcb_window_t)wid;
    xcb_atom_t marker = wm_atom(c, "_KEYSTACK_PROJECT_V1");
    if (!marker || !wm_layout_owner(c, win, pid)) { result = op ? 2 : 0; goto done; }
    uint32_t state = 0, token = 0;
    if (wm_prop32(c, win, wm_atom(c, "WM_STATE"), &state, 1) != 1) goto done;
    (void)wm_prop32(c, win, marker, &token, 1);
    if (!op) {
        if (state != 1) goto done;
        if (!token) {
            token = (uint32_t)stamp | 1u;
            xcb_change_property(c, XCB_PROP_MODE_REPLACE, win, marker, XCB_ATOM_CARDINAL, 32, 1, &token);
            if (xcb_flush(c) <= 0) goto done;
        }
        result = token;
    } else if (!token || token != stamp) result = 2;
    else if (op == 1) result = state == 1;
    else if (state == (op == 2 ? 3u : 1u)) result = 1;
    else if (state == 1 || state == 3) {
        if (op == 2) wm_x11_send(c, it.data->root, win, wm_atom(c, "WM_CHANGE_STATE"), 3, 0, 0, 0, 0);
        else xcb_map_window(c, win);
        result = xcb_flush(c) > 0;
    }
done:
    xcb_disconnect(c);
    return result;
}

// EWMH exposes a zero-based desktop index. Do not wrap at either edge.
static uint64_t wm_step_desktop(bool next) {
    if (wm_backend() != WM_X11) return 0;
    int screen = 0;
    xcb_connection_t *c = xcb_connect(NULL, &screen);
    if (!c) return 0;
    bool ok = false;
    if (!xcb_connection_has_error(c)) {
        xcb_screen_iterator_t it = xcb_setup_roots_iterator(xcb_get_setup(c));
        for (int i = 0; i < screen && it.rem; i++) xcb_screen_next(&it);
        if (it.rem) {
            xcb_window_t root = it.data->root;
            xcb_atom_t current = wm_atom(c, "_NET_CURRENT_DESKTOP");
            uint32_t n, index;
            if (wm_prop32(c, root, current, &index, 1) == 1 &&
                wm_prop32(c, root, wm_atom(c, "_NET_NUMBER_OF_DESKTOPS"), &n, 1) == 1 &&
                index < n && (next ? index + 1 < n : index > 0)) {
                wm_x11_send(c, root, root, current, next ? index + 1 : index - 1, XCB_CURRENT_TIME, 0, 0, 0);
                ok = xcb_flush(c) > 0;
            }
        }
    }
    xcb_disconnect(c);
    return ok;
}
