// The KDE StatusNotifierItem and libdbusmenu wire formats. Included by tray_linux.c.
// https://invent.kde.org/frameworks/kstatusnotifieritem/-/tree/master/src
// https://git.launchpad.net/libdbusmenu/plain/libdbusmenu-glib/dbus-menu.xml
#pragma once
#include "tray_linux_bus.h"

#define TRAY_ICON_SIZE 36
#define TRAY_ICON_NAME "keystack-symbolic"
typedef struct {
    uint64_t host;
    char name[96], tooltip[540];
    uint8_t icon[TRAY_ICON_SIZE * TRAY_ICON_SIZE * 4];
    bool have_icon;
} TrayItem;

#define IN(sig) "<arg type='" sig "' direction='in'/>"
#define OUT(sig) "<arg type='" sig "' direction='out'/>"
#define METHOD(n,args) "<method name='" n "'>" args "</method>"
#define PROP(n,sig) "<property name='" n "' type='" sig "' access='read'/>"
#define ITEM_PROPS(P) P("Category","s") P("Id","s") P("Title","s") P("Status","s") P("WindowId","i") \
    P("IconName","s") P("IconThemePath","s") P("IconPixmap","a(iiay)") P("OverlayIconName","s") \
    P("OverlayIconPixmap","a(iiay)") P("AttentionIconName","s") P("AttentionIconPixmap","a(iiay)") \
    P("AttentionMovieName","s") P("ToolTip","(sa(iiay)ss)") P("ItemIsMenu","b") P("Menu","o")
#define MENU_PROPS(P) P("Version","u") P("Status","s") P("TextDirection","s") P("IconThemePath","as")
#define COMMON_XML "<interface name='" TRAY_BUS ".Properties'>" METHOD("Get", IN("s") IN("s") OUT("v")) \
    METHOD("GetAll", IN("s") OUT("a{sv}")) "</interface><interface name='" TRAY_BUS ".Introspectable'>" \
    METHOD("Introspect", OUT("s")) "</interface>"
static const char item_xml[] = "<node>" COMMON_XML "<interface name='" TRAY_ITEM "'>"
    ITEM_PROPS(PROP) METHOD("Activate", IN("i") IN("i")) METHOD("SecondaryActivate", IN("i") IN("i"))
    METHOD("ContextMenu", IN("i") IN("i")) METHOD("Scroll", IN("i") IN("s"))
    "<signal name='NewToolTip'/><signal name='NewTitle'/><signal name='NewIcon'/>"
    "<signal name='NewStatus'><arg type='s'/></signal><signal name='NewOverlayIcon'/>"
    "<signal name='NewAttentionIcon'/><signal name='NewMenu'/></interface></node>";
static const char menu_xml[] = "<node>" COMMON_XML "<interface name='" TRAY_MENU "'>" MENU_PROPS(PROP)
    METHOD("GetLayout", IN("i") IN("i") IN("as") OUT("u") OUT("(ia{sv}av)"))
    METHOD("GetGroupProperties", IN("ai") IN("as") OUT("a(ia{sv})")) METHOD("GetProperty", IN("i") IN("s") OUT("v"))
    METHOD("Event", IN("i") IN("s") IN("v") IN("u")) METHOD("EventGroup", IN("a(isvu)") OUT("ai"))
    METHOD("AboutToShow", IN("i") OUT("b")) METHOD("AboutToShowGroup", IN("ai") OUT("ai") OUT("ai"))
    "<signal name='LayoutUpdated'><arg type='u'/><arg type='i'/></signal>"
    "<signal name='ItemsPropertiesUpdated'><arg type='a(ia{sv})'/><arg type='a(ias)'/></signal>"
    "<signal name='ItemActivationRequested'><arg type='i'/><arg type='u'/></signal></interface></node>";
#undef IN
#undef OUT
#undef METHOD
#undef PROP
#undef COMMON_XML

#define PAIR(k,s) {k,s},
typedef struct { const char *key, *sig; } TrayProp;
static const TrayProp item_props[] = { ITEM_PROPS(PAIR) {NULL,NULL} };
static const TrayProp menu_props[] = { MENU_PROPS(PAIR) {NULL,NULL} };
#undef PAIR
#undef ITEM_PROPS
#undef MENU_PROPS

// If any append fails, discard the entire message rather than closing or sending a partial value.
#define PUT(expr) do { if (!(expr)) return false; } while (0)
#define OPEN(parent,child,type,sig) PUT(d->message_iter_open_container(parent, type, sig, &child))
#define CLOSE(parent,child) PUT(d->message_iter_close_container(parent, &child))
#define BASIC(it,type,value) PUT(d->message_iter_append_basic(it, type, &(value)))

static bool tray_pixmaps(const SbDBusApi *d, TrayIter *v, const TrayItem *item) {
    TrayIter array, st, bytes;
    OPEN(v, array, 'a', "(iiay)");
    if (item && item->have_icon) {
        int32_t size = TRAY_ICON_SIZE;
        OPEN(&array, st, 'r', NULL);
        BASIC(&st, 'i', size); BASIC(&st, 'i', size);
        OPEN(&st, bytes, 'a', "y");
        const uint8_t *pixels = item->icon;
        PUT(d->message_iter_append_fixed_array(&bytes, 'y', &pixels, sizeof(item->icon)));
        CLOSE(&st, bytes); CLOSE(&array, st);
    }
    CLOSE(v, array);
    return true;
}

static bool tray_property(const SbDBusApi *d, TrayIter *out, const TrayItem *item, const TrayProp *p) {
    const char *k = p->key;
    TrayIter v, child;
    OPEN(out, v, 'v', p->sig);
    if (*p->sig == 's') {
        const char *s = "";
        if (!strcmp(k, "Category")) s = "ApplicationStatus";
        else if (!strcmp(k, "Id")) s = "keystack";
        else if (!strcmp(k, "Title")) s = "Keystack";
        else if (!strcmp(k, "Status")) s = item ? "Active" : "normal";
        else if (!strcmp(k, "IconName")) s = TRAY_ICON_NAME;
        else if (!strcmp(k, "TextDirection")) s = "ltr";
        PUT(sb_dbus_append_str(d, &v, s));
    } else if (*p->sig == 'o') {
        const char *path = TRAY_MENU_PATH;
        BASIC(&v, 'o', path);
    } else if (*p->sig == '(') {
        OPEN(&v, child, 'r', NULL);
        PUT(sb_dbus_append_str(d, &child, ""));
        PUT(tray_pixmaps(d, &child, NULL));
        PUT(sb_dbus_append_str(d, &child, "Keystack"));
        PUT(sb_dbus_append_str(d, &child, item->tooltip));
        CLOSE(&v, child);
    } else if (!strcmp(p->sig, "as")) {
        OPEN(&v, child, 'a', "s"); CLOSE(&v, child);
    } else if (*p->sig == 'a') {
        PUT(tray_pixmaps(d, &v, !strcmp(k, "IconPixmap") ? item : NULL));
    } else {
        uint32_t value = *p->sig == 'u' ? 3 : 0;
        BASIC(&v, *p->sig, value);
    }
    CLOSE(out, v);
    return true;
}

static bool tray_properties(const SbDBusApi *d, TrayIter *out, const TrayItem *item, const char *key) {
    TrayIter array, entry;
    if (!key) OPEN(out, array, 'a', "{sv}");
    for (const TrayProp *p = item ? item_props : menu_props; p->key; p++) {
        if (key) {
            if (!strcmp(p->key, key)) return tray_property(d, out, item, p);
            continue;
        }
        OPEN(&array, entry, 'e', NULL);
        PUT(sb_dbus_append_str(d, &entry, p->key));
        PUT(tray_property(d, &entry, item, p));
        CLOSE(&array, entry);
    }
    if (key) return false;
    CLOSE(out, array);
    return true;
}

// IDs index this table. The root and separator are never actionable. Hide is
// explicit (b=2), so two clicks queued in one frame cannot switch it back on.
static const struct { const char *label; int code; } rows[] = {
    {NULL, 0}, {"Open Keystack", GUI2_MENU_STATUS_OPEN}, {"Settings", GUI2_MENU_STATUS_SETTINGS},
    {"Hide Tray Icon", GUI2_MENU_TOGGLE_MENUBAR}, {NULL, 0}, {"Quit Keystack", 0}
};
#define ROW_COUNT ((int)(sizeof(rows) / sizeof(rows[0])))
static bool valid_row(int id) { return id >= 0 && id < ROW_COUNT; }

static bool tray_click(uint64_t host, int id, const char *event) {
    if (!valid_row(id)) return false;
    if (strcmp(event, "clicked") || !rows[id].label) return true;
    int code = rows[id].code;
    if (code) blood_ui_post_event(host, GUI2_EV_MENU, 0, code, code == GUI2_MENU_TOGGLE_MENUBAR ? 2 : 0);
    else blood_ui_post_event(host, GUI2_EV_QUIT, 2 /* QUIT_USER */, 0, 0);
    return true;
}

static bool tray_row(const SbDBusApi *d, TrayIter *out, int id, int depth, TrayIter names, bool layout) {
    TrayIter st, dict, children, v;
    OPEN(out, st, 'r', NULL);
    BASIC(&st, 'i', id);
    OPEN(&st, dict, 'a', "{sv}");
    const char *key = !id ? "children-display" : rows[id].label ? "label" : "type";
    const char *val = !id ? "submenu" : rows[id].label ? rows[id].label : "separator";
    TrayIter filter = names;
    bool include = !d->message_iter_get_arg_type(&filter);
    while (d->message_iter_get_arg_type(&filter)) {
        const char *s;
        d->message_iter_get_basic(&filter, &s);
        if (!strcmp(key, s)) { include = true; break; }
        d->message_iter_next(&filter);
    }
    if (include) PUT(sb_dbus_append_dict_sv_str(d, &dict, key, val));
    CLOSE(&st, dict);
    if (layout) {
        OPEN(&st, children, 'a', "v");
        if (!id && depth) for (int i = 1; i < ROW_COUNT; i++) {
            OPEN(&children, v, 'v', "(ia{sv}av)");
            PUT(tray_row(d, &v, i, 0, names, true));
            CLOSE(&children, v);
        }
        CLOSE(&st, children);
    }
    CLOSE(out, st);
    return true;
}

// Validate each whole signature before reading any untrusted iterators.
static bool tray_menu_call(const SbDBusApi *d, TrayIter *out, uint64_t host,
                           const char *method, const char *sig, TrayIter *in) {
    int32_t id, depth;
    const char *s;
    TrayIter names, ids, list, row;
    if (!strcmp(method, "GetLayout") && !strcmp(sig, "iias")) {
        d->message_iter_get_basic(in, &id); d->message_iter_next(in);
        d->message_iter_get_basic(in, &depth); d->message_iter_next(in);
        d->message_iter_recurse(in, &names);
        uint32_t revision = 1;
        BASIC(out, 'u', revision);
        return valid_row(id) && depth >= -1 && tray_row(d, out, id, depth, names, true);
    }
    if (!strcmp(method, "GetGroupProperties") && !strcmp(sig, "aias")) {
        d->message_iter_recurse(in, &ids); d->message_iter_next(in);
        d->message_iter_recurse(in, &names);
        OPEN(out, list, 'a', "(ia{sv})");
        bool wanted[ROW_COUNT] = {false};
        bool all = !d->message_iter_get_arg_type(&ids);
        while (d->message_iter_get_arg_type(&ids)) {
            d->message_iter_get_basic(&ids, &id);
            if (valid_row(id)) wanted[id] = true;
            d->message_iter_next(&ids);
        }
        for (id = 0; id < ROW_COUNT; id++) if (all || wanted[id]) PUT(tray_row(d, &list, id, 0, names, false));
        CLOSE(out, list);
        return true;
    }
    if (!strcmp(method, "GetProperty") && !strcmp(sig, "is")) {
        d->message_iter_get_basic(in, &id); d->message_iter_next(in);
        d->message_iter_get_basic(in, &s);
        if (!valid_row(id)) return false;
        if (!strcmp(s, "label")) return sb_dbus_append_var_str(d, out, rows[id].label);
        if (!strcmp(s, "type")) return sb_dbus_append_var_str(d, out, id && !rows[id].label ? "separator" : "standard");
        if (!strcmp(s, "children-display")) return sb_dbus_append_var_str(d, out, id ? "" : "submenu");
        if (strcmp(s, "enabled") && strcmp(s, "visible")) return false;
        uint32_t yes = 1;
        OPEN(out, row, 'v', "b"); BASIC(&row, 'b', yes); CLOSE(out, row);
        return true;
    }
    if (!strcmp(method, "Event") && !strcmp(sig, "isvu")) {
        d->message_iter_get_basic(in, &id); d->message_iter_next(in);
        d->message_iter_get_basic(in, &s);
        return tray_click(host, id, s);
    }
    if (!strcmp(method, "AboutToShow") && !strcmp(sig, "i")) {
        d->message_iter_get_basic(in, &id);
        uint32_t no = 0;
        BASIC(out, 'b', no);
        return valid_row(id);
    }
    bool events = !strcmp(method, "EventGroup") && !strcmp(sig, "a(isvu)");
    if (!events) {
        if (strcmp(method, "AboutToShowGroup") || strcmp(sig, "ai")) return false;
        OPEN(out, list, 'a', "i"); CLOSE(out, list);
    }
    OPEN(out, list, 'a', "i");
    d->message_iter_recurse(in, &ids);
    while (d->message_iter_get_arg_type(&ids)) {
        if (events) {
            d->message_iter_recurse(&ids, &row);
            d->message_iter_get_basic(&row, &id); d->message_iter_next(&row);
            d->message_iter_get_basic(&row, &s);
            tray_click(host, id, s);
        } else d->message_iter_get_basic(&ids, &id);
        if (!valid_row(id)) BASIC(&list, 'i', id);
        d->message_iter_next(&ids);
    }
    CLOSE(out, list);
    return true;
}
#undef PUT
#undef BASIC
#undef OPEN
#undef CLOSE

static void tray_method(const SbDBusApi *d, SbDBusConnection *c, const TrayItem *item, SbDBusMessage *m) {
    const char *path = d->message_get_path(m), *iface = d->message_get_interface(m);
    const char *method = d->message_get_member(m), *sig = d->message_get_signature(m);
    bool menu = !strcmp(path, TRAY_MENU_PATH);
    if (!menu && strcmp(path, TRAY_ITEM_PATH)) {
        sb_dbus_send_error(d, c, m, SB_DBUS_ERR_UNKNOWN_OBJECT, "Unknown object");
        return;
    }
    SbDBusMessage *reply = d->message_new_method_return(m);
    if (!reply) return;
    TrayIter in, out;
    d->message_iter_init(m, &in);
    d->message_iter_init_append(reply, &out);
    bool ok = false;
    const char *error = SB_DBUS_ERR_UNKNOWN_METHOD;
    if (!iface) iface = "";
    if (!strcmp(iface, TRAY_BUS ".Introspectable") && !strcmp(method, "Introspect") && !*sig) {
        ok = sb_dbus_append_str(d, &out, menu ? menu_xml : item_xml);
    } else if (!strcmp(iface, TRAY_BUS ".Properties") &&
               ((!strcmp(method, "GetAll") && !strcmp(sig,"s")) || (!strcmp(method,"Get") && !strcmp(sig,"ss")))) {
        const char *target, *key = NULL;
        d->message_iter_get_basic(&in, &target);
        if (d->message_iter_next(&in)) d->message_iter_get_basic(&in, &key);
        error = SB_DBUS_ERR_UNKNOWN_PROP;
        if (!*target || !strcmp(target, menu ? TRAY_MENU : TRAY_ITEM))
            ok = tray_properties(d, &out, menu ? NULL : item, key);
    } else if (menu && !strcmp(iface, TRAY_MENU)) {
        ok = tray_menu_call(d, &out, item->host, method, sig, &in);
    } else if (!menu && !strcmp(iface, TRAY_ITEM)) {
        if (!strcmp(sig, "ii") && (!strcmp(method, "Activate") || !strcmp(method, "SecondaryActivate"))) {
            blood_ui_post_event(item->host, GUI2_EV_HOTKEY, 0, 1 /* HOTKEY_TOGGLE */, 0);
            ok = true;
        } else ok = (!strcmp(method,"ContextMenu") && !strcmp(sig,"ii")) ||
                    (!strcmp(method,"Scroll") && !strcmp(sig,"is"));
    }
    if (!ok) sb_dbus_send_error(d, c, m, error, "Unknown member, item or signature");
    sb_dbus_send_and_unref(d, ok && !d->message_get_no_reply(m) ? c : NULL, reply);
}
