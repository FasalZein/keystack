// A separate GTK application and a pretend BlueZ on the VM's private D-Bus.
#include <gtk/gtk.h>
#include <gdk/gdkx.h>
#include <stdio.h>

static void devices(GDBusConnection *bus, const char *sender, const char *path,
                    const char *iface, const char *method, GVariant *args,
                    GDBusMethodInvocation *call, void *data) {
    (void)bus; (void)sender; (void)path; (void)iface; (void)method; (void)args; (void)data;
    GError *error = NULL;
    GVariant *reply = g_variant_parse(G_VARIANT_TYPE("(a{oa{sa{sv}}})"),
        "({'/org/bluez/hci0': {'org.bluez.Adapter1': {'Powered': <true>}},"
        "'/org/bluez/hci0/dev_02_11_22_33_44_AB': {"
        "'org.bluez.Device1': {'Paired': <true>, 'Connected': <true>,"
        "'Alias': <'Demo keyboard'>, 'Address': <'02:11:22:33:44:AB'>, 'Icon': <'input-keyboard'>},"
        "'org.bluez.Battery1': {'Percentage': <byte 68>}}},)", NULL, NULL, &error);
    g_assert_no_error(error);
    g_dbus_method_invocation_return_value(call, reply);
}

static void ready(GDBusConnection *bus, const char *name, void *window) {
    (void)bus; (void)name;
    printf("%lu\n", GDK_WINDOW_XID(gtk_widget_get_window(window)));
    fflush(stdout);
}

int main(void) {
    gtk_init(NULL, NULL);
    GtkWidget *window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(window), "Demo Editor");
    GtkWidget *bar = gtk_menu_bar_new();
    GtkWidget *file = gtk_menu_item_new_with_label("File");
    GtkWidget *menu = gtk_menu_new();
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_menu_item_new_with_label("New Demo"));
    gtk_menu_item_set_submenu(GTK_MENU_ITEM(file), menu);
    gtk_menu_shell_append(GTK_MENU_SHELL(bar), file);
    gtk_container_add(GTK_CONTAINER(window), bar);
    gtk_widget_show_all(window);

    GError *error = NULL;
    GDBusConnection *bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, NULL, &error);
    g_assert_no_error(error);
    GDBusNodeInfo *info = g_dbus_node_info_new_for_xml(
        "<node><interface name='org.freedesktop.DBus.ObjectManager'>"
        "<method name='GetManagedObjects'><arg direction='out' type='a{oa{sa{sv}}}'/>"
        "</method></interface></node>", &error);
    g_assert_no_error(error);
    static const GDBusInterfaceVTable api = { .method_call = devices };
    g_dbus_connection_register_object(bus, "/", info->interfaces[0], &api, NULL, NULL, &error);
    g_assert_no_error(error);
    g_bus_own_name_on_connection(bus, "org.bluez", G_BUS_NAME_OWNER_FLAGS_NONE, ready, NULL, window, NULL);
    gtk_main();
}
