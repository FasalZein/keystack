// tests/tray_linux.sh: private session bus, mock panel, real headless Linux shell inbox.
#include "gui2_linux.h"
#include "tray_linux_bus.h"
#include <gio/gio.h>
#include <unistd.h>

#define WATCHER "org.kde.StatusNotifierWatcher"
#define ITEM "org.kde.StatusNotifierItem"
#define MENU "com.canonical.dbusmenu"
#define BUS "org.freedesktop.DBus"
static GDBusConnection *panel;
static char *service;
static guint registrations;

static GVariant *call(const char *dest, const char *path, const char *iface, const char *method,
                      GVariant *args, const char *type) {
    GError *err = NULL;
    GVariant *r = g_dbus_connection_call_sync(panel, dest, path, iface, method, args,
        G_VARIANT_TYPE(type), 0, 2000, NULL, &err);
    g_assert_no_error(err);
    return r;
}

static void registration(GDBusConnection *c, const char *sender, const char *path, const char *iface,
                         const char *method, GVariant *args, GDBusMethodInvocation *inv, gpointer data) {
    (void)c; (void)sender; (void)path; (void)iface; (void)data;
    g_assert_cmpstr(method, ==, "RegisterStatusNotifierItem");
    g_free(service);
    g_variant_get(args, "(s)", &service);
    g_assert_true(g_str_has_prefix(service, ITEM "-"));
    registrations++;
    g_dbus_method_invocation_return_value(inv, NULL);
}

static void watcher(gboolean up) {
    GVariant *r = call(BUS, "/org/freedesktop/DBus", BUS, up ? "RequestName" : "ReleaseName",
        up ? g_variant_new("(su)", WATCHER, 4) : g_variant_new("(s)", WATCHER), "(u)");
    guint result;
    g_variant_get(r, "(u)", &result);
    g_assert_cmpuint(result, ==, 1);
    g_variant_unref(r);
}

static void wait_registration(guint count) {
    while (registrations < count) g_main_context_iteration(NULL, TRUE);
    g_assert_cmpuint(registrations, ==, count);
    g_print("registration %u: %s\n", count, service);
}

static void appeared(GDBusConnection *c, const char *name, const char *owner, gpointer data) {
    (void)c; (void)name; (void)owner;
    *(gboolean *)data = TRUE;
}

static void vanished(GDBusConnection *c, const char *name, gpointer data) {
    (void)c; (void)name;
    *(gboolean *)data = FALSE;
}

static gboolean owned(const char *name) {
    GVariant *r = call(BUS, "/org/freedesktop/DBus", BUS, "NameHasOwner", g_variant_new("(s)", name), "(b)");
    gboolean yes;
    g_variant_get(r, "(b)", &yes);
    g_variant_unref(r);
    return yes;
}

static void expect(uint64_t host, unsigned kind, int action, int detail, unsigned mods) {
    HostEvent ev;
    g_assert_cmpuint(blood_ui_poll(host, 1000, &ev, 1), ==, 1);
    g_assert_cmpuint(ev.kind, ==, kind);
    g_assert_cmpuint(ev.mods, ==, mods);
    g_assert_cmpint(ev.a, ==, action);
    g_assert_cmpint(ev.b, ==, detail);
}

static void event(int id, const char *name) {
    g_variant_unref(call(service, "/MenuBar", MENU, "Event",
        g_variant_new("(isvu)", id, name, g_variant_new_int32(0), 0), "()"));
}

static void probe(uint64_t host) {
    GVariant *xml = call(service, "/StatusNotifierItem", BUS ".Introspectable", "Introspect", NULL, "(s)");
    const char *text;
    g_variant_get(xml, "(&s)", &text);
    GDBusNodeInfo *node = g_dbus_node_info_new_for_xml(text, NULL);
    g_assert_nonnull(node);
    g_assert_nonnull(g_dbus_interface_info_lookup_method(g_dbus_node_info_lookup_interface(node, ITEM), "Activate"));
    g_dbus_node_info_unref(node);
    g_variant_unref(xml);
    GVariant *r = call(service, "/StatusNotifierItem", BUS ".Properties", "GetAll",
                       g_variant_new("(s)", ITEM), "(a{sv})");
    GVariant *props = g_variant_get_child_value(r, 0);
    const char *value;
    g_assert_true(g_variant_lookup(props, "Status", "&s", &value));
    g_assert_cmpstr(value, ==, "Active");
    g_assert_true(g_variant_lookup(props, "Menu", "&o", &value));
    g_assert_cmpstr(value, ==, "/MenuBar");
    g_assert_true(g_variant_lookup(props, "Id", "&s", &value));
    g_assert_cmpstr(value, ==, "keystack");
    GVariant *tip = g_variant_lookup_value(props, "ToolTip", G_VARIANT_TYPE("(sa(iiay)ss)"));
    g_assert_nonnull(tip);
    g_variant_get_child(tip, 3, "&s", &value);
    g_assert_cmpstr(value, ==, "00:42");
    g_variant_unref(tip);
    GVariant *icons = g_variant_lookup_value(props, "IconPixmap", G_VARIANT_TYPE("a(iiay)"));
    g_assert_nonnull(icons);
    int w, h;
    GVariant *bytes;
    g_variant_get_child(icons, 0, "(ii@ay)", &w, &h, &bytes);
    g_assert_cmpint(w, >, 0);
    g_assert_cmpint(h, ==, w);
    g_assert_cmpuint(g_variant_n_children(bytes), ==, 4 * w * h);
    const guint8 *pixels = g_variant_get_data(bytes);
    g_assert_cmpuint(pixels[0], ==, 0);
    g_assert_cmpuint(pixels[(w * h / 2 + w / 5) * 4], >, 0);
    g_assert_cmpuint(pixels[(w * h / 2 + 11) * 4], ==, 0); // the K cutout
    g_print("Active keystack with %dx%d ARGB icon\n", w, h);
    g_variant_unref(bytes); g_variant_unref(icons); g_variant_unref(props); g_variant_unref(r);

    r = call(service, "/MenuBar", MENU, "GetLayout", g_variant_new("(ii^as)", 0, -1,
             (const char *[]){NULL}), "(u(ia{sv}av))");
    GVariant *layout = g_variant_get_child_value(r, 1);
    GVariant *children = g_variant_get_child_value(layout, 2);
    g_assert_cmpuint(g_variant_n_children(children), ==, 5);
    const char *labels[] = {"Open Keystack", "Settings", "Hide Tray Icon", "separator", "Quit Keystack"};
    for (int i = 0; i < 5; i++) {
        GVariant *child, *dict;
        int id;
        g_variant_get_child(children, i, "v", &child);
        g_variant_get(child, "(i@a{sv}*)", &id, &dict, NULL);
        g_assert_cmpint(id, ==, i+1);
        g_assert_true(g_variant_lookup(dict, i == 3 ? "type" : "label", "&s", &value));
        g_assert_cmpstr(value, ==, labels[i]);
        g_print("%d: %s\n", id, value);
        g_variant_unref(dict); g_variant_unref(child);
    }
    g_variant_unref(children); g_variant_unref(layout); g_variant_unref(r);
    r = call(service, "/MenuBar", MENU, "GetLayout", g_variant_new("(ii^as)", 0, 0,
             (const char *[]){"label", NULL}), "(u(ia{sv}av))");
    layout = g_variant_get_child_value(r, 1);
    children = g_variant_get_child_value(layout, 2);
    g_assert_cmpuint(g_variant_n_children(children), ==, 0);
    g_variant_unref(children); g_variant_unref(layout); g_variant_unref(r);
    GError *error = NULL;
    g_assert_null(g_dbus_connection_call_sync(panel, service, "/MenuBar", MENU, "Event",
        g_variant_new("(is)", 5, "clicked"), NULL, 0, 2000, NULL, &error));
    g_assert_true(g_dbus_error_is_remote_error(error));
    g_clear_error(&error);
    event(5, "hovered");
    g_variant_unref(call(service, "/StatusNotifierItem", ITEM, "Activate", g_variant_new("(ii)", 0, 0), "()"));
    expect(host, GUI2_EV_HOTKEY, 1, 0, 0);
    GVariantBuilder events;
    g_variant_builder_init(&events, G_VARIANT_TYPE("a(isvu)"));
    g_variant_builder_add(&events, "(isvu)", 1, "clicked", g_variant_new_int32(0), 0);
    g_variant_builder_add(&events, "(isvu)", -1, "clicked", g_variant_new_int32(0), 0);
    r = call(service, "/MenuBar", MENU, "EventGroup", g_variant_new("(a(isvu))", &events), "(ai)");
    GVariant *errors = g_variant_get_child_value(r, 0);
    g_assert_cmpuint(g_variant_n_children(errors), ==, 1);
    int bad;
    g_variant_get_child(errors, 0, "i", &bad);
    g_assert_cmpint(bad, ==, -1);
    g_variant_unref(errors); g_variant_unref(r);
    expect(host, GUI2_EV_MENU, GUI2_MENU_STATUS_OPEN, 0, 0);
    event(2, "clicked"); expect(host, GUI2_EV_MENU, GUI2_MENU_STATUS_SETTINGS, 0, 0);
    event(3, "clicked"); expect(host, GUI2_EV_MENU, GUI2_MENU_TOGGLE_MENUBAR, 2, 0);
}

int main(void) {
    alarm(15);
    uint64_t host = blood_ui_open(750, 460, NULL, 0, UI_WINDOW_HEADLESS_DAEMON);
    g_assert_cmpuint(host, !=, 0);
    if (!g_getenv("DBUS_SESSION_BUS_ADDRESS")) {
        g_assert_false(switchblade_mac_set_menu_bar_visible(host, 1));
        g_assert_nonnull(strstr(tray_doctor(), "no session bus"));
        g_assert_true(blood_ui_post_event(host, GUI2_EV_HOTKEY, 0, 1, 0));
        expect(host, GUI2_EV_HOTKEY, 1, 0, 0);
        g_assert_true(blood_ui_close(host));
        g_print("tray: no session bus; shell still responsive\n");
        return 0;
    }
    g_assert_true(switchblade_mac_set_menu_bar_title(host, (const uint8_t *)"00:42", 5));
    panel = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL);
    g_assert_nonnull(panel);
    GDBusNodeInfo *info = g_dbus_node_info_new_for_xml("<node><interface name='" WATCHER "'>"
        "<method name='RegisterStatusNotifierItem'><arg type='s'/></method></interface></node>", NULL);
    GDBusInterfaceVTable vtable = { .method_call = registration };
    guint id = g_dbus_connection_register_object(panel, "/StatusNotifierWatcher", info->interfaces[0],
                                                 &vtable, NULL, NULL, NULL);
    g_assert_cmpuint(id, !=, 0);
    switchblade_mac_set_menu_bar_visible(host, 1);
    char *name = g_strdup_printf(ITEM "-%d-1", getpid());
    gboolean present = FALSE;
    guint watch = g_bus_watch_name_on_connection(panel, name, 0, appeared, vanished, &present, NULL);
    while (!present) g_main_context_iteration(NULL, TRUE);
    g_assert_nonnull(strstr(tray_doctor(), "no StatusNotifierWatcher"));
    g_assert_true(switchblade_mac_set_menu_bar_visible(host, 1));
    g_free(name);
    watcher(TRUE); wait_registration(1);
    g_assert_nonnull(strstr(tray_doctor(), "StatusNotifierWatcher present"));
    probe(host);
    switchblade_mac_set_menu_bar_visible(host, 0);
    while (present) g_main_context_iteration(NULL, TRUE);
    g_assert_false(owned(service));
    switchblade_mac_set_menu_bar_visible(host, 1);
    wait_registration(2);
    // A panel restart replaces the unique owner, not just its well-known name.
    watcher(FALSE);
    g_dbus_connection_unregister_object(panel, id);
    GDBusConnection *previous = panel;
    panel = g_dbus_connection_new_for_address_sync(g_getenv("DBUS_SESSION_BUS_ADDRESS"),
        G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT | G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION,
        NULL, NULL, NULL);
    g_assert_nonnull(panel);
    g_assert_cmpstr(g_dbus_connection_get_unique_name(previous), !=, g_dbus_connection_get_unique_name(panel));
    id = g_dbus_connection_register_object(panel, "/StatusNotifierWatcher", info->interfaces[0],
                                            &vtable, NULL, NULL, NULL);
    g_assert_cmpuint(id, !=, 0);
    watcher(TRUE); wait_registration(3);
    while (!present) g_main_context_iteration(NULL, TRUE);
    event(5, "clicked"); expect(host, GUI2_EV_QUIT, 0, 0, 2);
    g_assert_true(blood_ui_close(host));
    while (present) g_main_context_iteration(NULL, TRUE);
    g_bus_unwatch_name(watch);
    g_object_unref(previous);
    g_assert_false(owned(service));
    g_print("tray: activate, open, settings, hide/show, watcher restart and quit passed\n");
    g_dbus_connection_unregister_object(panel, id);
    g_dbus_node_info_unref(info);
    g_object_unref(panel);
    g_free(service);
    return 0;
}
