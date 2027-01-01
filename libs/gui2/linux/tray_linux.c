// Linux tray. A single worker owns the private bus and both objects, from
// RequestName to disconnect. No desktop pointers cross threads: clicks enter
// the shell through its generation-checked handle and ordinary wake pipe.
#define _GNU_SOURCE
#include "gui2_linux.h"
#include "tray_linux_protocol.h"
#include <errno.h>
#include <limits.h>
#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <sys/eventfd.h>
#include <unistd.h>

typedef struct DBusWatch DBusWatch;
typedef struct {
    SbDBusApi d;
    sb_dbus_bool_t (*set_watches)(SbDBusConnection *, sb_dbus_bool_t (*)(DBusWatch *, void *),
                                 void (*)(DBusWatch *, void *), void (*)(DBusWatch *, void *),
                                 void *, void (*)(void *));
    int (*fd)(DBusWatch *);
    unsigned (*flags)(DBusWatch *);
    sb_dbus_bool_t (*enabled)(DBusWatch *);
    sb_dbus_bool_t (*handle)(DBusWatch *, unsigned);
    sb_dbus_bool_t (*validate_utf8)(const char *, SbDBusError *);
} TrayBus;
static TrayBus bus;
static pthread_once_t init = PTHREAD_ONCE_INIT;

static void load_bus(void) {
    if (!sb_dbus_load(&bus.d, "libdbus-1.so.3")) return;
    void *dl = dlopen("libdbus-1.so.3", RTLD_LAZY | RTLD_LOCAL);
#define BIND(field, symbol) sb_dbus_bind(dl, "dbus_" symbol, &bus.field, sizeof(bus.field))
    bus.d.ready = dl && BIND(set_watches, "connection_set_watch_functions") &&
        BIND(fd, "watch_get_unix_fd") && BIND(enabled, "watch_get_enabled") &&
        BIND(flags, "watch_get_flags") && BIND(handle, "watch_handle") && BIND(validate_utf8, "validate_utf8");
#undef BIND
}

// One read and one write watch on a private Unix connection. The library may
// remove a watch during handle(); rebuild the poll set after each dispatch.
typedef struct { DBusWatch *slots[2]; } Watches;
static sb_dbus_bool_t add_watch(DBusWatch *watch, void *data) {
    Watches *w = data;
    for (int i = 0; i < 2; i++) if (!w->slots[i]) { w->slots[i] = watch; return 1; }
    return 0;
}
static void remove_watch(DBusWatch *watch, void *data) {
    Watches *w = data;
    for (int i = 0; i < 2; i++) if (w->slots[i] == watch) w->slots[i] = NULL;
}

static void load_icon(TrayItem *item) {
    char exe[PATH_MAX], path[PATH_MAX];
    ssize_t n = readlink("/proc/self/exe", exe, sizeof(exe));
    if (n < 1 || (size_t)n >= sizeof(exe)) return;
    exe[n] = 0;
    char *slash = strrchr(exe, '/');
    if (!slash) return;
    *slash = 0;
    // usr/bin in every package (including AppDir), .build in a checkout.
    const char *dirs[] = {"../share/icons/hicolor/scalable/status", "../assets/icons"};
    for (size_t i = 0; i < 2; i++) {
        int len = snprintf(path, sizeof(path), "%s/%s/" TRAY_ICON_NAME ".svg", exe, dirs[i]);
        if (len <= 0 || (size_t)len >= sizeof(path)) continue;
        if (!gui2_linux_rasterize_svg_rgba(path, TRAY_ICON_SIZE, TRAY_ICON_SIZE, item->icon)) continue;
        for (size_t j = 0; j < sizeof(item->icon); j += 4) {
            uint8_t *px = item->icon + j, a = px[3];
            px[3] = px[2]; px[2] = px[1]; px[1] = px[0]; px[0] = a;
        }
        item->have_icon = true;
        break;
    }
}

// The panel thread owns worker lifetime under control. Only text is shared
// with the worker. In particular joining never holds a lock the worker takes.
static pthread_mutex_t control = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t text_lock = PTHREAD_MUTEX_INITIALIZER;
static struct {
    uint64_t host;
    pthread_t worker;
    int wake;
    atomic_bool stop;
    atomic_int status; // 0 unavailable, 1 off, 2 watcher confirmed, 3 waiting
    char timer[256], meeting[256];
} tray = { .wake = -1 };

static void wake_worker(void) {
    if (tray.wake < 0) return;
    while (eventfd_write(tray.wake, 1) < 0 && errno == EINTR) {}
}

static void tooltip(TrayItem *item) {
    pthread_mutex_lock(&text_lock);
    snprintf(item->tooltip, sizeof(item->tooltip), "%s%s%s", tray.timer,
             *tray.timer && *tray.meeting ? " · " : "", tray.meeting);
    pthread_mutex_unlock(&text_lock);
}

static bool subscribe_watcher(const SbDBusApi *d, SbDBusConnection *c, const TrayItem *item) {
    SbDBusMessage *reply = tray_bus_call(d, c, "RequestName", item->name);
    if (!reply) return false;
    TrayIter it;
    uint32_t result = 0;
    if (d->message_iter_init(reply, &it) && d->message_iter_get_arg_type(&it) == 'u')
        d->message_iter_get_basic(&it, &result);
    d->message_unref(reply);
    if (result != 1) return false; // DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER
    reply = tray_bus_call(d, c, "AddMatch", "type='signal',sender='" TRAY_BUS "',interface='" TRAY_BUS
                          "',member='NameOwnerChanged',arg0='" TRAY_WATCHER "'");
    if (!reply) return false;
    d->message_unref(reply);
    return true;
}

// Take the initial owner snapshot after subscribing. Ignore any signals
// preceding its reply: they are already reflected in that snapshot. Send to
// the unique owner so a replacement never receives a stale registration.
static void register_owner(const SbDBusApi *d, SbDBusConnection *c, const TrayItem *item,
                           SbDBusMessage *m, uint32_t *snapshot, uint32_t *registration, char *expected) {
    if (*registration && d->message_get_reply_serial(m) == *registration) {
        const char *from = d->message_get_sender(m);
        if (from && !strcmp(from, expected)) {
            atomic_store(&tray.status, d->message_get_type(m) == SB_DBUS_MESSAGE_TYPE_METHOD_RETURN ? 2 : 0);
            *registration = 0;
        }
        return;
    }
    const char *sender = d->message_get_sender(m);
    if (!sender || strcmp(sender, TRAY_BUS)) return;
    TrayIter in;
    if (*snapshot) {
        if (d->message_get_reply_serial(m) != *snapshot) return;
        *snapshot = 0;
        if (d->message_get_type(m) != SB_DBUS_MESSAGE_TYPE_METHOD_RETURN || strcmp(d->message_get_signature(m), "s")) {
            atomic_store(&tray.status, 0);
            return;
        }
        d->message_iter_init(m, &in);
    } else {
        if (d->message_get_type(m) != SB_DBUS_MESSAGE_TYPE_SIGNAL ||
            strcmp(d->message_get_member(m), "NameOwnerChanged") || strcmp(d->message_get_signature(m), "sss")) return;
        const char *name;
        d->message_iter_init(m, &in);
        d->message_iter_get_basic(&in, &name);
        if (strcmp(name, TRAY_WATCHER)) return;
        d->message_iter_next(&in); d->message_iter_next(&in);
    }
    const char *owner;
    d->message_iter_get_basic(&in, &owner);
    *registration = 0;
    if (!*owner || strlen(owner) >= 256) { atomic_store(&tray.status, 0); return; }
    atomic_store(&tray.status, 3);
    strcpy(expected, owner);
    SbDBusMessage *call = d->message_new_method_call(owner, "/StatusNotifierWatcher", TRAY_WATCHER,
                                                     "RegisterStatusNotifierItem");
    if (!call) { atomic_store(&tray.status, 0); return; }
    TrayIter args;
    d->message_iter_init_append(call, &args);
    if (!sb_dbus_append_str(d, &args, item->name) || !d->connection_send(c, call, registration))
        atomic_store(&tray.status, 0);
    d->message_unref(call);
}

static void serve(TrayItem *item, SbDBusConnection *c) {
    const SbDBusApi *d = &bus.d;
    Watches watches = {0};
    if (!subscribe_watcher(d, c, item)) return;
    uint32_t snapshot = 0, registration = 0;
    char expected[256] = {0};
    SbDBusMessage *query = d->message_new_method_call(TRAY_BUS, TRAY_BUS_PATH, TRAY_BUS, "GetNameOwner");
    if (!query) return;
    TrayIter args;
    d->message_iter_init_append(query, &args);
    if (sb_dbus_append_str(d, &args, TRAY_WATCHER)) d->connection_send(c, query, &snapshot);
    d->message_unref(query);
    if (!snapshot || !bus.set_watches(c, add_watch, remove_watch, NULL, &watches, NULL)) return;
    while (!atomic_load(&tray.stop) && d->connection_get_is_connected(c)) {
        SbDBusMessage *m;
        while (!atomic_load(&tray.stop) && (m = d->connection_pop_message(c))) {
            if (d->message_get_type(m) == SB_DBUS_MESSAGE_TYPE_METHOD_CALL) tray_method(d, c, item, m);
            else register_owner(d, c, item, m, &snapshot, &registration, expected);
            d->message_unref(m);
        }
        if (atomic_load(&tray.stop) || !d->connection_get_is_connected(c)) break;
        struct pollfd fds[] = {{tray.wake, POLLIN, 0}, {-1, 0, 0}, {-1, 0, 0}};
        for (int i = 0; i < 2; i++) {
            DBusWatch *w = watches.slots[i];
            if (!w || !bus.enabled(w)) continue;
            fds[i+1].fd = bus.fd(w);
            unsigned flags = bus.flags(w);
            fds[i+1].events = ((flags & 1) ? POLLIN : 0) | ((flags & 2) ? POLLOUT : 0);
        }
        if (poll(fds, 3, -1) < 0) { if (errno == EINTR) continue; break; }
        if (fds[0].revents) {
            eventfd_t n;
            (void)eventfd_read(tray.wake, &n);
            if (atomic_load(&tray.stop)) break;
            tooltip(item);
            sb_dbus_send_and_unref(d, c, d->message_new_signal(TRAY_ITEM_PATH, TRAY_ITEM, "NewToolTip"));
        }
        for (int i = 0; i < 2; i++) {
            short events = fds[i+1].revents;
            if (!events) continue;
            unsigned flags = ((events & POLLIN) ? 1 : 0) | ((events & POLLOUT) ? 2 : 0) |
                             ((events & POLLERR) ? 4 : 0) | ((events & POLLHUP) ? 8 : 0);
            if ((events & POLLNVAL) || !bus.handle(watches.slots[i], flags)) goto done;
            break;
        }
    }
done:
    // Remove callbacks while their stack-owned slots are still live.
    bus.set_watches(c, NULL, NULL, NULL, NULL, NULL);
}

static void *worker(void *unused) {
    (void)unused;
    TrayItem item = { .host = tray.host };
    snprintf(item.name, sizeof(item.name), TRAY_ITEM "-%d-1", getpid());
    load_icon(&item);
    while (!atomic_load(&tray.stop)) {
        tooltip(&item);
        SbDBusConnection *c = tray_bus_open(&bus.d);
        if (c) {
            serve(&item, c);
            atomic_store(&tray.status, 0);
            sb_dbus_close_private(&bus.d, &c);
        }
        else { atomic_store(&tray.status, 0); }
        // A dead session bus is different from an absent panel. Only retry
        // the former; with a live bus NameOwnerChanged is the only trigger.
        struct pollfd fd = {tray.wake, POLLIN, 0};
        if (atomic_load(&tray.stop)) break;
        if (poll(&fd, 1, 5000) > 0) {
            eventfd_t n;
            (void)eventfd_read(tray.wake, &n);
        }
    }
    return NULL;
}

uint64_t switchblade_mac_menu_bar_status(uint64_t host) {
    if (!host) return 0;
    pthread_mutex_lock(&control);
    uint64_t status = tray.wake < 0 ? 1 : tray.host == host ? (uint64_t)atomic_load(&tray.status) : 0;
    pthread_mutex_unlock(&control);
    return status;
}

uint64_t switchblade_mac_set_menu_bar_visible(uint64_t host, uint64_t visible) {
    if (!host) return 0;
    pthread_mutex_lock(&control);
    if (tray.wake >= 0 && ((tray.host == host && !visible) || (tray.host != host && visible))) {
        atomic_store(&tray.stop, true);
        wake_worker();
        pthread_join(tray.worker, NULL);
        close(tray.wake);
        tray.wake = -1;
    }
    if (visible && tray.wake < 0) {
        pthread_once(&init, load_bus);
        if (tray.host != host) tray.timer[0] = tray.meeting[0] = 0;
        tray.host = host;
        char buf[512];
        if (bus.d.ready && tray_address(buf, sizeof(buf))) {
            atomic_store(&tray.status, 3);
            atomic_store(&tray.stop, false);
            tray.wake = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
            if (tray.wake >= 0 && pthread_create(&tray.worker, NULL, worker, NULL)) {
                close(tray.wake);
                tray.wake = -1;
            }
        }
    }
    bool ok = !visible || tray.wake >= 0;
    pthread_mutex_unlock(&control);
    return ok;
}

static uint64_t set_text(uint64_t host, const uint8_t *text, uint64_t n, char *dst) {
    if (!host || (n && !text)) return 0;
    pthread_mutex_lock(&control);
    pthread_once(&init, load_bus);
    bool ok = bus.d.ready && (tray.wake < 0 || tray.host == host);
    if (ok) {
        pthread_mutex_lock(&text_lock);
        if (tray.host != host) {
            tray.timer[0] = tray.meeting[0] = 0;
            tray.host = host;
        }
        if (n >= sizeof(tray.timer)) {
            n = sizeof(tray.timer) - 1;
            while (n && (text[n] & 0xc0) == 0x80) n--;
        }
        if (n) memcpy(dst, text, n);
        dst[n] = 0;
        if (!bus.validate_utf8(dst, NULL)) { dst[0] = 0; ok = false; }
        pthread_mutex_unlock(&text_lock);
        wake_worker();
    }
    pthread_mutex_unlock(&control);
    return ok;
}

uint64_t switchblade_mac_set_menu_bar_title(uint64_t host, const uint8_t *title, uint64_t title_len) {
    return set_text(host, title, title_len, tray.timer);
}
uint64_t switchblade_mac_set_menu_bar_meeting(uint64_t host, const uint8_t *line, uint64_t line_len) {
    return set_text(host, line, line_len, tray.meeting);
}
