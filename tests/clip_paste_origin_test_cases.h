// Included by tests/clip_paste_linux_test.c after clip_paste_ai_pin_test_cases.h (uses its
// os_lin_active_target stub). A plain paste goes only to the window the
// launcher opened over; another focused window gets no keys and the text stays on the clipboard.

static void origin_paste_expect(const char *clog, const char *wlog, bool sent) {
    int prev = reset_paste_events();
    uint64_t t = switchblade_mac_ax_paste_back(1u, (const uint8_t *)"hi", 2u, 0u);
    CHECK(t >= 2u);
    CHECK(wait_paste_event(prev, 2000) == (sent ? (int32_t)t : -(int32_t)t));
    char out[64] = { 0 };
    read_file_str(clog, out, sizeof(out));
    CHECK(strcmp(out, "hi") == 0);
    CHECK((access(wlog, F_OK) == 0) == sent);
    unlink(clog);
    unlink(wlog);
}

static void test_paste_goes_to_origin_window(const char *root) {
    char bin[256], clog[256], wlog[256], script[512];
    snprintf(bin, sizeof(bin), "%s/bin_origin", root);
    snprintf(clog, sizeof(clog), "%s/origin_clip.log", root);
    snprintf(wlog, sizeof(wlog), "%s/origin_wtype.log", root);
    CHECK(mkdir(bin, 0700) == 0);
    snprintf(script, sizeof(script), "#!/bin/sh\n/bin/cat > '%s'\nexit 0\n", clog);
    write_script(bin, "wl-copy", script);
    snprintf(script, sizeof(script), "#!/bin/sh\nprintf '%%s' \"$*\" > '%s'\n", wlog);
    write_script(bin, "wtype", script);
    unsetenv("XDG_CURRENT_DESKTOP");
    unsetenv("XDG_SESSION_DESKTOP");
    unsetenv("DISPLAY");
    setenv("WAYLAND_DISPLAY", "wayland-test-0", 1);
    setenv("PATH", bin, 1);

    // 1. Opened over code; the launcher is focused when the paste starts; code returns: keys.
    set_active_target("code", "Code", 0u, 0x101u, 0);
    os_lin_paste_remember_origin();
    set_active_target("code", "Code", 0u, 0x101u, 1);
    origin_paste_expect(clog, wlog, true);

    // 2. Opened over code, but a notification or another app (foot) has the focus: no keys.
    set_active_target("foot", "foot", 0u, 0x202u, 1);
    origin_paste_expect(clog, wlog, false);

    // 3. Same app, other window (the first one closed): no keys.
    set_active_target("code", "Code", 0u, 0x303u, 1);
    origin_paste_expect(clog, wlog, false);

    // 4. Launcher still focused after the focus wait: no keys.
    set_active_target("code", "Code", 0u, 0x101u, 9);
    origin_paste_expect(clog, wlog, false);

    // 5. Paste while the launcher is hidden: the focused window at that moment is the origin;
    //    focus moves to foot before the keys: no keys.
    set_active_target("code", "Code", 0u, 0x101u, 0);
    int prev = reset_paste_events();
    uint64_t t = switchblade_mac_ax_paste_back(1u, (const uint8_t *)"hi", 2u, 0u);
    CHECK(t >= 2u);
    set_active_target("foot", "foot", 0u, 0x202u, 0);
    CHECK(wait_paste_event(prev, 2000) == -(int32_t)t);
    CHECK(access(wlog, F_OK) != 0);
    unlink(clog);

    // 6. The desktop names no focused window (GNOME/KDE Wayland): today's paste stays.
    set_active_target(NULL, NULL, 0u, 0u, 0);
    os_lin_paste_remember_origin();
    origin_paste_expect(clog, wlog, true);
}
