// Waits until a maximized or fullscreen X11 window has its normal frame back, so that the next
// _NET_MOVERESIZE_WINDOW is counted from the right extents. Included once, by os_linux_wm.c.
#pragma once

static uint64_t wm_mono_ms(void) {
    struct timespec ts = { 0, 0 };
    (void)clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000uLL + (uint64_t)ts.tv_nsec / 1000000uLL;
}

static void wm_x11_read_extents(xcb_connection_t *c, xcb_window_t win,
                                xcb_atom_t a_ext, xcb_atom_t a_gtk, OsLinX11Extents *out) {
    if (wm_prop32(c, win, a_ext, out->net, 4) != 4) memset(out->net, 0, sizeof(out->net));
    if (wm_prop32(c, win, a_gtk, out->gtk, 4) != 4) memset(out->gtk, 0, sizeof(out->gtk));
}

static void wm_x11_wait_unmax(xcb_connection_t *c, xcb_window_t win, xcb_atom_t a_state,
                              xcb_atom_t a_max_v, xcb_atom_t a_max_h, xcb_atom_t a_fs,
                              xcb_atom_t a_ext, xcb_atom_t a_gtk, OsLinX11Extents *cur) {
    (void)xcb_flush(c);
    OsLinX11UnmaxWait uw = { .before = *cur, .start_ms = wm_mono_ms(), .cleared_ms = 0, .cleared = false };
    const struct timespec step = { 0, (long)OS_LIN_X11_UNMAX_POLL_MS * 1000000L };
    for (;;) {
        uint32_t states[32];
        uint32_t ns = wm_prop32(c, win, a_state, states, 32);
        bool still = os_lin_x11_state_is_max_or_fs(states, ns, a_max_v, a_max_h, a_fs);
        wm_x11_read_extents(c, win, a_ext, a_gtk, cur);
        if (os_lin_x11_unmax_wait_done(&uw, still, cur, wm_mono_ms())) break;
        (void)nanosleep(&step, NULL);
    }
}
