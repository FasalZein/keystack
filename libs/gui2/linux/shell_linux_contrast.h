// Included in the portal bridge to share its optional libdbus ABI on X11 and
// Wayland. Subscribe before reading; never make a portal round trip on the UI thread.
#pragma once

#define SB_SETTINGS_IFACE "org.freedesktop.portal.Settings"
#define SB_APPEARANCE "org.freedesktop.appearance"

typedef struct SbContrastWatch {
    pthread_t thread;
    int stop[2];
    LinuxShell *shell;
} SbContrastWatch;

static void contrast_value(LinuxShell *s, const SbDBusApi *a, SbDBusMessageIter it) {
    // Read returns vv, SettingChanged returns v. Ignore malformed payloads.
    for (int i = 0; i < 2 && a->iter_get_arg_type(&it) == SB_DBUS_TYPE_VARIANT; ++i) {
        SbDBusMessageIter inner;
        a->iter_recurse(&it, &inner);
        it = inner;
    }
    if (a->iter_get_arg_type(&it) != SB_DBUS_TYPE_UINT32) return;
    uint32_t v;
    a->iter_get_basic(&it, &v);
    sb_sh_push_ev(s, (HostEvent){ .kind = KS_CONTRAST, .a = v == 1u, .t_ns = sb_sh_mono_ns() });
    sb_sh_wake(s);
}

static void contrast_initial(LinuxShell *s, const SbDBusApi *a, SbDBusConn *conn) {
    // Read (rather than ReadOne) also works on version 1 portals.
    SbDBusMsg *req = a->msg_new_method_call(SB_PORTAL_BUS_NAME, SB_PORTAL_OBJ_PATH, SB_SETTINGS_IFACE, "Read");
    if (!req) return;
    const char *ns = SB_APPEARANCE, *key = "contrast";
    SbDBusMessageIter it;
    a->iter_init_append(req, &it);
    if (a->iter_append_basic(&it, SB_DBUS_TYPE_STRING, &ns) && a->iter_append_basic(&it, SB_DBUS_TYPE_STRING, &key)) {
        SbDBusMsg *reply = a->conn_send_with_reply_and_block(conn, req, SB_HK_PORTAL_WAIT_MS, NULL);
        if (reply) {
            if (a->iter_init(reply, &it)) contrast_value(s, a, it);
            a->msg_unref(reply);
        }
    }
    a->msg_unref(req);
}

static bool contrast_field(const SbDBusApi *a, SbDBusMessageIter *it, const char *expected) {
    if (a->iter_get_arg_type(it) != SB_DBUS_TYPE_STRING) return false;
    const char *value = NULL;
    a->iter_get_basic(it, &value);
    return value && !strcmp(value, expected) && a->iter_next(it);
}

static void *contrast_watch(void *ctx) {
    SbContrastWatch *watch = ctx;
    SbDBusApi a = {0};
    if (!sb_hk_dbus_load(&a, "libdbus-1.so.3")) return NULL;
    SbDBusConn *conn = a.bus_get_private(SB_DBUS_BUS_SESSION, NULL);
    if (!conn) return NULL;
    a.conn_set_exit_on_disconnect(conn, 0u);
    a.bus_add_match(conn, "type='signal',sender='" SB_PORTAL_BUS_NAME "',path='" SB_PORTAL_OBJ_PATH
        "',interface='" SB_SETTINGS_IFACE "',member='SettingChanged',arg0='" SB_APPEARANCE "',arg1='contrast'", NULL);
    contrast_initial(watch->shell, &a, conn);
    struct pollfd fds[] = { { .fd = watch->stop[0], .events = POLLIN }, { .fd = -1, .events = POLLIN } };
    if (a.conn_get_unix_fd(conn, &fds[1].fd)) {
        while (a.conn_read_write(conn, 0)) {
            SbDBusMsg *msg;
            while ((msg = a.conn_pop_message(conn)) != NULL) {
                SbDBusMessageIter it;
                if (a.msg_is_signal(msg, SB_SETTINGS_IFACE, "SettingChanged") && a.iter_init(msg, &it) &&
                    contrast_field(&a, &it, SB_APPEARANCE) && contrast_field(&a, &it, "contrast")) {
                    contrast_value(watch->shell, &a, it);
                }
                a.msg_unref(msg);
            }
            int n;
            do { n = poll(fds, 2, -1); } while (n < 0 && errno == EINTR);
            if (n < 0 || fds[0].revents || !(fds[1].revents & POLLIN)) break;
        }
    }
    a.conn_close(conn);
    a.conn_unref(conn);
    return NULL;
}

void sb_sh_contrast_start(LinuxShell *s) {
    if (!sb_hk_portal_has_bus_env()) return;
    SbContrastWatch *watch = calloc(1, sizeof(*watch));
    if (!watch) return;
    watch->shell = s;
    if (pipe2(watch->stop, O_CLOEXEC) != 0) { free(watch); return; }
    if (pthread_create(&watch->thread, NULL, contrast_watch, watch) != 0) {
        close(watch->stop[0]);
        close(watch->stop[1]);
        free(watch);
        return;
    }
    s->contrast = watch;
}

void sb_sh_contrast_stop(LinuxShell *s) {
    SbContrastWatch *watch = s->contrast;
    if (!watch) return;
    close(watch->stop[1]); // POLLHUP interrupts the idle bus wait.
    pthread_join(watch->thread, NULL);
    close(watch->stop[0]);
    free(watch);
    s->contrast = NULL;
}
