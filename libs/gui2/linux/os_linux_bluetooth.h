// BlueZ over the system bus. Only enumerate paired devices. Never start discovery,
// pair a new device or modify trust, radio state or services.
#include "a11y_linux_dbus.h"
#include <inttypes.h>

typedef struct {
    uint64_t host, addr, op;
    char bytes[16384];
    size_t len;
} BluezJob;

typedef struct {
    const char *address, *alias, *icon;
    sb_dbus_bool_t paired, connected;
    int battery;
} BluezDevice;

static SbDBusApi bz;
static pthread_mutex_t bz_lock = PTHREAD_MUTEX_INITIALIZER;
static BluezJob bz_result;
static uint64_t bz_pending;

static SbDBusMessage *bluez_call(SbDBusConnection *bus, const char *path, const char *iface, const char *method, int ms) {
    SbDBusMessage *req = bz.message_new_method_call("org.bluez", path, iface, method);
    if (!req) return NULL;
    SbDBusMessage *res = bz.connection_send_with_reply_and_block(bus, req, ms, NULL);
    bz.message_unref(req);
    if (res && bz.message_get_type(res) != SB_DBUS_MESSAGE_TYPE_METHOD_RETURN) {
        bz.message_unref(res);
        return NULL;
    }
    return res;
}

// For each dict entry return the key and leave value on the second field.
static const char *bluez_next(SbDBusMessageIter *array, SbDBusMessageIter *value) {
    if (bz.message_iter_get_arg_type(array) != SB_DBUS_TYPE_DICT_ENTRY) return NULL;
    bz.message_iter_recurse(array, value);
    const char *key = NULL;
    bz.message_iter_get_basic(value, &key);
    bz.message_iter_next(value);
    bz.message_iter_next(array);
    return key;
}

static void bluez_properties(SbDBusMessageIter *dict, const char *iface, BluezDevice *dev, bool *adapter, bool *powered) {
    bool device = !strcmp(iface, "org.bluez.Device1");
    bool battery = !strcmp(iface, "org.bluez.Battery1");
    bool controller = !strcmp(iface, "org.bluez.Adapter1");
    if (!device && !battery && !controller) return;
    if (controller) *adapter = true;
    SbDBusMessageIter props, box, val;
    bz.message_iter_recurse(dict, &props);
    const char *key;
    while ((key = bluez_next(&props, &box))) {
        bz.message_iter_recurse(&box, &val);
        int type = bz.message_iter_get_arg_type(&val);
        if (device && type == 's') {
            if (!strcmp(key, "Address")) bz.message_iter_get_basic(&val, &dev->address);
            if (!strcmp(key, "Alias")) bz.message_iter_get_basic(&val, &dev->alias);
            if (!strcmp(key, "Icon")) bz.message_iter_get_basic(&val, &dev->icon);
        } else if (device && type == 'b') {
            if (!strcmp(key, "Paired")) bz.message_iter_get_basic(&val, &dev->paired);
            if (!strcmp(key, "Connected")) bz.message_iter_get_basic(&val, &dev->connected);
        } else if (battery && type == 'y' && !strcmp(key, "Percentage")) {
            uint8_t pct;
            bz.message_iter_get_basic(&val, &pct);
            if (pct <= 100) dev->battery = pct;
        } else if (controller && type == 'b' && !strcmp(key, "Powered")) {
            sb_dbus_bool_t on;
            bz.message_iter_get_basic(&val, &on);
            if (on) *powered = true;
        }
    }
}

static uint64_t bluez_address(const char *s) {
    if (!s || strlen(s) != 17) return 0;
    uint64_t addr = 0;
    for (unsigned i = 0; i < 17; i++) {
        if (i % 3 == 2) { if (s[i] != ':') return 0; continue; }
        if (!isxdigit((unsigned char)s[i])) return 0;
        addr = addr * 16 + (s[i] <= '9' ? s[i] - '0' : tolower((unsigned char)s[i]) - 'a' + 10);
    }
    return addr;
}

static void bluez_row(BluezJob *job, const BluezDevice *d, uint64_t addr) {
    if (!d->alias || !d->alias[0] || strlen(d->alias) > 512 || strpbrk(d->alias, "\r\n\t")) return;
    const char *icon = d->icon ? d->icon : "";
    const char *kind = strstr(icon, "head") ? "headphones" : strstr(icon, "keyboard") ? "keyboard" :
                       strstr(icon, "mouse") ? "mouse" : strstr(icon, "speaker") ? "speaker" : "other";
    char battery[8] = "-";
    if (d->battery >= 0) snprintf(battery, sizeof(battery), "%d", d->battery);
    size_t left = sizeof(job->bytes) - job->len;
    int n = snprintf(job->bytes + job->len, left, "BT\t%012" PRIX64 "\t%s\t%s\t%d\t%s\t-\t-\t-\t0\n",
                     addr, d->alias, kind, !!d->connected, battery);
    if (n > 0 && (size_t)n < left) job->len += (size_t)n;
}

static void bluez_status(BluezJob *job, const char *status) {
    job->len = (size_t)snprintf(job->bytes, sizeof(job->bytes), "BT_V1\nSTATUS\t%s\n", status);
}

static void bluez_devices(SbDBusConnection *bus, BluezJob *job, bool act) {
    SbDBusMessage *objects = bluez_call(bus, "/", "org.freedesktop.DBus.ObjectManager", "GetManagedObjects", 1800);
    if (!objects) return;
    SbDBusMessageIter top, array, fields, interfaces, props;
    if (strcmp(bz.message_get_signature(objects), "a{oa{sa{sv}}}") || !bz.message_iter_init(objects, &top)) {
        bz.message_unref(objects);
        return;
    }
    bool adapter = false, powered = false;
    bluez_status(job, "ready");
    bz.message_iter_recurse(&top, &array);
    const char *path, *iface;
    while ((path = bluez_next(&array, &fields))) {
        BluezDevice d = { .battery = -1 };
        bz.message_iter_recurse(&fields, &interfaces);
        while ((iface = bluez_next(&interfaces, &props))) bluez_properties(&props, iface, &d, &adapter, &powered);
        uint64_t addr = bluez_address(d.address);
        if (!d.paired || !addr) continue;
        if (!act) bluez_row(job, &d, addr);
        else if (addr == job->addr) {
            const char *method = job->op == SWITCHBLADE_BT_OP_CONNECT ? "Connect" : "Disconnect";
            SbDBusMessage *reply = bluez_call(bus, path, "org.bluez.Device1", method, 10000);
            if (reply) bz.message_unref(reply);
            break;
        }
    }
    if (!powered) bluez_status(job, adapter ? "power_off" : "unsupported");
    bz.message_unref(objects);
}

static void *bluez_worker(void *arg) {
    BluezJob *job = arg;
    uint64_t host = job->host;
    bluez_status(job, "unsupported");
    if (bz.ready || sb_dbus_load(&bz, "libdbus-1.so.3")) {
        SbDBusConnection *bus = bz.connection_open_private("unix:path=/run/dbus/system_bus_socket", NULL);
        if (bus) {
            bz.connection_set_exit_on_disconnect(bus, 0);
            if (bz.bus_register(bus, NULL)) {
                if (job->addr) bluez_devices(bus, job, true);
                bluez_status(job, "unsupported");
                bluez_devices(bus, job, false);
            }
            sb_dbus_close_private(&bz, &bus);
        }
    }
    pthread_mutex_lock(&bz_lock);
    bz_result = *job;
    bz_pending = 0;
    pthread_mutex_unlock(&bz_lock);
    free(job);
    gui2_linux_shell_post_menu(host, SWITCHBLADE_MENU_BLUETOOTH_READY, 0);
    return NULL;
}

static bool bluez_start(uint64_t host, uint64_t addr, uint64_t op) {
    if (!host || gui2_linux_shell_is_headless(host)) return false;
    pthread_mutex_lock(&bz_lock);
    bool accepted = !addr && bz_pending == host;
    if (!bz_pending) {
        BluezJob *job = calloc(1, sizeof(*job));
        if (job) {
            job->host = host; job->addr = addr; job->op = op;
            pthread_t worker;
            if (!pthread_create(&worker, NULL, bluez_worker, job)) {
                bz_pending = host;
                accepted = true;
                pthread_detach(worker);
            } else free(job);
        }
    }
    pthread_mutex_unlock(&bz_lock);
    return accepted;
}

uint64_t switchblade_mac_bluetooth_request(uint64_t host, uint64_t ask) {
    (void)ask;
    return bluez_start(host, 0, 0);
}

uint64_t switchblade_mac_bluetooth_read(uint64_t host, uint8_t *buf, uint64_t cap) {
    pthread_mutex_lock(&bz_lock);
    size_t n = buf && bz_result.host == host && bz_result.len <= cap ? bz_result.len : 0;
    if (n) memcpy(buf, bz_result.bytes, n);
    pthread_mutex_unlock(&bz_lock);
    return n;
}

uint64_t switchblade_mac_bluetooth_action(uint64_t host, uint64_t addr, uint64_t op) {
    if (!addr || addr > 0xffffffffffffULL || (op != SWITCHBLADE_BT_OP_CONNECT && op != SWITCHBLADE_BT_OP_DISCONNECT)) return 0;
    return bluez_start(host, addr, op);
}
