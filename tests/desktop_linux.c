// Real Linux host ABI against Xvfb/Openbox, Sway and a private demo desktop.
#include "gui2_linux.h"
#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <glib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures, x_error;
static void check(bool ok, const char *name) {
    printf("%s: %s\n", ok ? "PASS" : "FAIL", name);
    failures += !ok;
}

static int grab_error(Display *d, XErrorEvent *err) {
    (void)d;
    x_error = err->error_code;
    return 0;
}

// Check the server's passive grab from an independent connection; don't type
// into a window or assume that registration returning true means it's active.
static int try_grab(Display *d) {
    Window root = DefaultRootWindow(d);
    int key = XKeysymToKeycode(d, XK_k);
    XErrorHandler old = XSetErrorHandler(grab_error);
    x_error = 0;
    XGrabKey(d, key, ControlMask, root, False, GrabModeAsync, GrabModeAsync);
    XSync(d, False);
    XSetErrorHandler(old);
    if (!x_error) XUngrabKey(d, key, ControlMask, root);
    XSync(d, False);
    return x_error;
}

static Window active(Display *d) {
    Atom actual;
    int format;
    unsigned long count, rest;
    unsigned char *data = NULL;
    Window win = None;
    if (XGetWindowProperty(d, DefaultRootWindow(d), XInternAtom(d, "_NET_ACTIVE_WINDOW", False),
            0, 1, False, AnyPropertyType, &actual, &format, &count, &rest, &data) == Success &&
            count == 1 && format == 32) win = *(Window *)data;
    XFree(data);
    return win;
}

static void x11(uint64_t h, uint64_t pid, Window target) {
    Display *d = XOpenDisplay(NULL);
    if (!d) { check(false, "open second X11 client"); return; }
    check(!try_grab(d) && blood_ui_register_hotkey(h, 7, 40, UI_MOD_CMD) &&
          try_grab(d) == BadAccess && blood_ui_unregister_hotkey(h, 7) && !try_grab(d),
          "X11 Ctrl+K exclusive grab and release");
    gint64 end = g_get_monotonic_time() + 3000000;
    while ((!active(d) || active(d) == target) && g_get_monotonic_time() < end) g_usleep(20000);
    Window before = active(d);
    bool sent = switchblade_mac_windows_action(h, target, pid, SWITCHBLADE_WIN_OP_FOCUS);
    end = g_get_monotonic_time() + 3000000;
    while (active(d) != target && g_get_monotonic_time() < end) g_usleep(20000);
    check(before && before != target && sent && active(d) == target, "X11 focus switched to Demo Editor");
    XCloseDisplay(d);

    uint8_t buf[65536] = {0};
    bool started = switchblade_mac_menu_items_request(h, pid, 0, buf, sizeof(buf));
    memset(buf, 0, sizeof(buf));
    end = g_get_monotonic_time() + 4000000;
    while (started && !switchblade_mac_menu_items_read(h, buf, sizeof(buf)-1) &&
           g_get_monotonic_time() < end) g_usleep(20000);
    puts((char *)buf);
    check(strstr((char *)buf, "P\t0\t0\tFile\n") && strstr((char *)buf, "\tNew Demo\n"),
          "AT-SPI published GTK File > New Demo");
    memset(buf, 0, sizeof(buf));
    started = switchblade_mac_bluetooth_request(h, 0);
    end = g_get_monotonic_time() + 4000000;
    while (started && !switchblade_mac_bluetooth_read(h, buf, sizeof(buf)-1) &&
           g_get_monotonic_time() < end) g_usleep(20000);
    puts((char *)buf);
    check(strstr((char *)buf, "STATUS\tready\nBT\t0211223344AB\tDemo keyboard\tkeyboard\t1\t68\t") != NULL,
          "BlueZ paired keyboard, connection and battery");
}

int main(int argc, char **argv) {
    static const uint8_t paths[] = "/tmp/one file\n/tmp/two%";
    setvbuf(stdout, NULL, _IOLBF, 0);
    if (argc < 3 || strcmp(argv[1], "--demo")) return 2;
    uint64_t h = blood_ui_open(420, 260, (const uint8_t *)"Demo", 4, UI_WINDOW_STANDARD);
    if (!h || gui2_linux_shell_is_headless(h)) { puts("FAIL: no display surface"); return 1; }
    if (!strcmp(argv[2], "write")) {
        check(switchblade_mac_write_clipboard_files(h, paths, sizeof(paths)-1), "publish grouped files");
    } else if (!strcmp(argv[2], "read")) {
        uint8_t buf[1024], kind = 0;
        size_t n = switchblade_mac_clipboard_poll(h, buf, sizeof(buf));
        check(n == sizeof(paths)-1 && !memcmp(buf, paths, n) &&
              switchblade_mac_clipboard_read_rich(h, 2, &kind, 1) && kind == '1', "capture two paths as files");
    } else if (argc == 5 && !strcmp(argv[2], "x11")) {
        x11(h, strtoul(argv[3], NULL, 10), strtoul(argv[4], NULL, 10));
    } else return 2;
    blood_ui_close(h);
    return failures != 0;
}
