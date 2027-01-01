// Private session bus connection. Shared with --doctor, never the process-global bus.
#pragma once
#include "a11y_linux_dbus.h"
#include <stdlib.h>
#include <stdio.h>
#include <sys/stat.h>

#define TRAY_BUS "org.freedesktop.DBus"
#define TRAY_BUS_PATH "/org/freedesktop/DBus"
#define TRAY_WATCHER "org.kde.StatusNotifierWatcher"
#define TRAY_ITEM "org.kde.StatusNotifierItem"
#define TRAY_ITEM_PATH "/StatusNotifierItem"
#define TRAY_MENU "com.canonical.dbusmenu"
#define TRAY_MENU_PATH "/MenuBar"

typedef SbDBusMessageIter TrayIter;

// Only the bus daemon, never a panel, gets a synchronous call. Bound Hello too:
// dbus_bus_register would wait for the default timeout and hold a global lock.
static inline SbDBusMessage *tray_bus_call(const SbDBusApi *d, SbDBusConnection *c,
                                         const char *method, const char *arg) {
    SbDBusMessage *m = d->message_new_method_call(TRAY_BUS, TRAY_BUS_PATH, TRAY_BUS, method);
    if (!m) return NULL;
    if (arg) {
        TrayIter it;
        d->message_iter_init_append(m, &it);
        uint32_t no_queue = 4;
        if (!sb_dbus_append_str(d, &it, arg) ||
            (!strcmp(method, "RequestName") && !d->message_iter_append_basic(&it, 'u', &no_queue))) {
            d->message_unref(m);
            return NULL;
        }
    }
    SbDBusMessage *reply = d->connection_send_with_reply_and_block(c, m, 500, NULL);
    d->message_unref(m);
    return reply;
}

// Match the portal host: a systemd user session may only set XDG_RUNTIME_DIR.
// Never attempt D-Bus autolaunch or open an arbitrary file as a socket.
static inline const char *tray_address(char *buf, size_t cap) {
    const char *address = getenv("DBUS_SESSION_BUS_ADDRESS");
    if (address && *address) return address;
    const char *dir = getenv("XDG_RUNTIME_DIR");
    if (!dir || dir[0] != '/' || strpbrk(dir, ",;%")) return NULL;
    int n = snprintf(buf, cap, "unix:path=%s/bus", dir);
    struct stat st;
    if (n <= 0 || (size_t)n >= cap || stat(buf + strlen("unix:path="), &st) || !S_ISSOCK(st.st_mode)) return NULL;
    return buf;
}

static inline SbDBusConnection *tray_bus_open(const SbDBusApi *d) {
    char buf[512];
    const char *address = tray_address(buf, sizeof(buf));
    if (!address) return NULL;
    SbDBusConnection *c = d->connection_open_private(address, NULL);
    if (!c) return NULL;
    d->connection_set_exit_on_disconnect(c, 0);
    SbDBusMessage *hello = tray_bus_call(d, c, "Hello", NULL);
    if (hello) d->message_unref(hello);
    else sb_dbus_close_private(d, &c);
    return c;
}

static inline const char *tray_doctor(void) {
    SbDBusApi d;
    if (!sb_dbus_load(&d, "libdbus-1.so.3")) return "unavailable (no libdbus-1)";
    SbDBusConnection *c = tray_bus_open(&d);
    if (!c) return "unavailable (no session bus)";
    const char *result = "watcher check failed";
    SbDBusMessage *reply = tray_bus_call(&d, c, "NameHasOwner", TRAY_WATCHER);
    if (reply) {
        TrayIter it;
        sb_dbus_bool_t present = 0;
        if (d.message_iter_init(reply, &it) && d.message_iter_get_arg_type(&it) == 'b') {
            d.message_iter_get_basic(&it, &present);
            result = present ? "StatusNotifierWatcher present" : "no StatusNotifierWatcher (GNOME needs AppIndicator)";
        }
        d.message_unref(reply);
    }
    sb_dbus_close_private(&d, &c);
    return result;
}
