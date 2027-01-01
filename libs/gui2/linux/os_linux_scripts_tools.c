// Linux audio (pactl), color picker and OCR (tesseract).
#define _GNU_SOURCE
#include "os_linux_internal.h"
#include "os_linux_audio.h"
#include "os_linux_mic.h"
#include "os_linux_power.h"

// ============================================================================
// PipeWire / PulseAudio Audio Device Switcher & Volume (pactl)
// ============================================================================
uint64_t switchblade_mac_audio_read(uint8_t *buf, uint64_t cap) {
    return os_lin_audio_read(buf, cap);
}

uint64_t switchblade_mac_audio_read_passive(uint8_t *buf, uint64_t cap) {
    return switchblade_mac_audio_read(buf, cap);
}

static uint64_t spawn_detached_pactl(const char *subcmd, const char *arg1, const char *arg2) {
    char *argv[5] = { (char *)"pactl", (char *)subcmd, (char *)arg1, (char *)arg2, NULL };
    return gui2_linux_spawn_detached(argv) ? 1u : 0u;
}

static bool run_pactl(const char *subcmd, const char *arg1, const char *arg2) {
    char *argv[5] = { (char *)"pactl", (char *)subcmd, (char *)arg1, (char *)arg2, NULL };
    Gui2LinuxChildOpts opts = { .timeout_ms = 200, .merge_stderr = false, .drain_to_eof = false, .force_c_locale = true };
    char out[64] = { 0 };
    int code = 127;
    (void)gui2_linux_run_child(argv, &opts, out, sizeof(out), &code);
    return code == 0;
}

uint64_t switchblade_mac_audio_set_default(uint64_t id, uint64_t inp) {
    if (id == 0 || id > UINT32_MAX || !os_lin_has_cmd("pactl")) return 0;
    const char *name = NULL;
    for (uint32_t i = 0; i < g_audio_dev_count; i++) {
        if (g_audio_devs[i].id == id && g_audio_devs[i].is_input == (inp != 0)) {
            name = g_audio_devs[i].pactl_name;
            break;
        }
    }
    if (!name) return 0;
    return spawn_detached_pactl(inp ? "set-default-source" : "set-default-sink", name, NULL);
}

uint64_t switchblade_mac_audio_set_volume(uint64_t pct) {
    if (!os_lin_has_cmd("pactl")) return 0;
    if (pct > 100) pct = 100;
    char arg[32]; snprintf(arg, sizeof(arg), "%llu%%", (unsigned long long)pct);
    // Wait for the volume write so unmuting never precedes it (and the caller's reload sees both).
    if (!run_pactl("set-sink-volume", "@DEFAULT_SINK@", arg)) return 0;
    if (pct > 0) (void)run_pactl("set-sink-mute", "@DEFAULT_SINK@", "0");
    return 1u;
}

uint64_t switchblade_mac_audio_set_mute(uint64_t m) {
    if (!os_lin_has_cmd("pactl")) return 0;
    return spawn_detached_pactl("set-sink-mute", "@DEFAULT_SINK@", m ? "1" : "0");
}

#include "tray_linux_bus.h"
#include <time.h>

// A login1 idle inhibitor belongs to this process only. Never inhibit explicit
// suspend, request interactive authorization, or leave a helper child behind.
static int keep_awake_fd = -1, timer_hold_fd = -1; // Keep Awake's and a near timer's own inhibitor.
static int acquire_idle_inhibitor(const char *why) {
    static SbDBusApi d;
    static bool loaded;
    if (!loaded) loaded = sb_dbus_load(&d, "libdbus-1.so.3");
    if (!loaded) return -1;
    SbDBusConnection *c = d.connection_open_private("unix:path=/run/dbus/system_bus_socket", NULL);
    if (!c) return -1;
    d.connection_set_exit_on_disconnect(c, 0);
    SbDBusMessage *hello = tray_bus_call(&d, c, "Hello", NULL);
    SbDBusMessage *call = hello ? d.message_new_method_call("org.freedesktop.login1",
        "/org/freedesktop/login1", "org.freedesktop.login1.Manager", "Inhibit") : NULL;
    if (hello) d.message_unref(hello);
    int fd = -1;
    if (call) {
        SbDBusMessageIter it;
        d.message_iter_init_append(call, &it);
        if (sb_dbus_append_str(&d, &it, "idle") && sb_dbus_append_str(&d, &it, "Keystack") &&
            sb_dbus_append_str(&d, &it, why) && sb_dbus_append_str(&d, &it, "block")) {
            SbDBusMessage *reply = d.connection_send_with_reply_and_block(c, call, 500, NULL);
            if (reply) {
                if (d.message_iter_init(reply, &it) && d.message_iter_get_arg_type(&it) == 'h')
                    d.message_iter_get_basic(&it, &fd); // libdbus duplicates with CLOEXEC.
                d.message_unref(reply);
            }
        }
        d.message_unref(call);
    }
    sb_dbus_close_private(&d, &c);
    return fd;
}

uint64_t switchblade_mac_system_command(uint64_t op) {
    if (op == SWITCHBLADE_SYS_OP_CONTINUOUS_MS) {
        struct timespec now;
        if (clock_gettime(CLOCK_BOOTTIME, &now)) return 0;
        return (uint64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
    }
    if (op == SWITCHBLADE_SYS_OP_WIFI_SETTINGS) {
        char *gnome[] = { "gnome-control-center", "wifi", NULL };
        char *kde[] = { "systemsettings", "kcm_networkmanagement", NULL };
        char *nm[] = { "nm-connection-editor", NULL };
        return (os_lin_has_cmd(gnome[0]) && gui2_linux_spawn_detached(gnome)) ||
               (os_lin_has_cmd(kde[0]) && gui2_linux_spawn_detached(kde)) ||
               (os_lin_has_cmd(nm[0]) && gui2_linux_spawn_detached(nm));
    }
    if (op == SWITCHBLADE_SYS_OP_KEEP_AWAKE_STATUS) return keep_awake_fd >= 0;
    if (op == SWITCHBLADE_SYS_OP_KEEP_AWAKE_TOGGLE) {
        if (keep_awake_fd >= 0) {
            close(keep_awake_fd);
            keep_awake_fd = -1;
            return 1;
        }
        keep_awake_fd = acquire_idle_inhibitor("Keep Awake");
        return keep_awake_fd >= 0 ? 2 : 0;
    }
    if (op == SWITCHBLADE_SYS_OP_TIMER_HOLD_OFF) { if (timer_hold_fd >= 0) close(timer_hold_fd); timer_hold_fd = -1; return 1; }
    if (op == SWITCHBLADE_SYS_OP_TIMER_HOLD_ON) return (timer_hold_fd >= 0 || (timer_hold_fd = acquire_idle_inhibitor("Timer due soon")) >= 0) ? 2 : 0;
    if (op == SWITCHBLADE_SYS_OP_POWER_SOURCE) return os_lin_power_source();
    if (op == SWITCHBLADE_SYS_OP_BATTERY_SAVER) return os_lin_battery_saver();
    if (op == SWITCHBLADE_SYS_OP_MIC_STATUS) return os_lin_mic(-1);
    if (op == SWITCHBLADE_SYS_OP_MIC_SET_MUTED) return os_lin_mic(1);
    if (op == SWITCHBLADE_SYS_OP_MIC_SET_UNMUTED) return os_lin_mic(0);
    return 0;
}

// ============================================================================
// Color Picker (session-aware) & Screen OCR (grim + slurp + tesseract)
// ============================================================================
static bool color_pick_is_hyprland(bool is_wl) {
    const char *sig = getenv("HYPRLAND_INSTANCE_SIGNATURE");
    if (!is_wl || !sig || !sig[0] || strchr(sig, '/')) return false;
    char path[512];
    struct stat st;
    const char *rt = getenv("XDG_RUNTIME_DIR");
    if (rt && rt[0]) {
        int n = snprintf(path, sizeof(path), "%s/hypr/%s/.socket.sock", rt, sig);
        if (n > 0 && (size_t)n < sizeof(path) && stat(path, &st) == 0 && S_ISSOCK(st.st_mode)) return true;
    }
    int n = snprintf(path, sizeof(path), "/tmp/hypr/%s/.socket.sock", sig);
    return n > 0 && (size_t)n < sizeof(path) && stat(path, &st) == 0 && S_ISSOCK(st.st_mode);
}

static bool color_pick_parse_rgb(const char *out, int32_t *packed_out) {
    const char *h = strchr(out, '#');
    if (h && strlen(h) >= 7) {
        int r1 = os_lin_hex_val(h[1]), r2 = os_lin_hex_val(h[2]);
        int g1 = os_lin_hex_val(h[3]), g2 = os_lin_hex_val(h[4]);
        int b1 = os_lin_hex_val(h[5]), b2 = os_lin_hex_val(h[6]);
        if (r1 >= 0 && r2 >= 0 && g1 >= 0 && g2 >= 0 && b1 >= 0 && b2 >= 0) {
            *packed_out = ((r1 * 16 + r2) << 16) | ((g1 * 16 + g2) << 8) | (b1 * 16 + b2);
            return true;
        }
    }
    // GTK3/GTK4 zenity --color-selection prints rgb(r,g,b) or rgba(r,g,b,a).
    const char *p = strstr(out, "rgb");
    if (p) {
        int r = -1, g = -1, b = -1;
        if ((sscanf(p, "rgb(%d , %d , %d)", &r, &g, &b) == 3 ||
             sscanf(p, "rgba(%d , %d , %d ,", &r, &g, &b) == 3) &&
            r >= 0 && r <= 255 && g >= 0 && g <= 255 && b >= 0 && b <= 255) {
            *packed_out = (r << 16) | (g << 8) | b;
            return true;
        }
    }
    return false;
}

static void *color_pick_thread(void *arg) {
    uint64_t host = (uint64_t)(uintptr_t)arg;
    // Omit hyprpicker's -n (--notify) so it does not double-notify alongside Switchblade.
    char *argv_hp[] = { (char *)"hyprpicker", NULL };
    char *argv_xc[] = { (char *)"xcolor", NULL };
    char *argv_kd[] = { (char *)"kdialog", (char *)"--getcolor", NULL };
    char *argv_kc[] = { (char *)"kcolorchooser", (char *)"--print", NULL };
    char *argv_zn[] = { (char *)"zenity", (char *)"--color-selection", NULL };
    char *argv_gp[] = { (char *)"gpick", (char *)"-p", (char *)"-s", (char *)"-o", NULL };

    const char *wl = getenv("WAYLAND_DISPLAY"), *st = getenv("XDG_SESSION_TYPE");
    const char *x11 = getenv("DISPLAY"), *de = getenv("XDG_CURRENT_DESKTOP");
    bool is_wl = (wl && wl[0]) || (st && strcmp(st, "wayland") == 0);
    bool is_gnome = de && (strcasestr(de, "GNOME") || strcasestr(de, "Unity") ||
                           strcasestr(de, "Pantheon") || strcasestr(de, "Budgie"));
    typedef struct { char *const *argv; int cancel_code; } PickerCand;
    PickerCand cands[6];
    size_t nc = 0;
    // hyprpicker >= 0.4.6 exits 2 on Escape (older releases exit 0) and 1 on errors.
    if (color_pick_is_hyprland(is_wl)) cands[nc++] = (PickerCand){ argv_hp, 2 };
    if (!is_wl && x11 && x11[0]) cands[nc++] = (PickerCand){ argv_xc, 1 };
    if (is_gnome) cands[nc++] = (PickerCand){ argv_zn, 1 };
    cands[nc++] = (PickerCand){ argv_kd, 1 };
    cands[nc++] = (PickerCand){ argv_kc, 1 };
    if (!is_gnome) cands[nc++] = (PickerCand){ argv_zn, 1 };
    cands[nc++] = (PickerCand){ argv_gp, 1 };

    Gui2LinuxChildOpts opts = { .timeout_ms = 120000, .merge_stderr = false, .drain_to_eof = true };
    for (size_t i = 0; i < nc; i++) {
        if (!os_lin_has_cmd(cands[i].argv[0])) continue;
        char out[128] = { 0 };
        int code = 127;
        size_t got = gui2_linux_run_child(cands[i].argv, &opts, out, sizeof(out), &code);
        if (got > 0 && code == 0) {
            os_lin_trim_nl(out);
            int32_t packed = 0;
            if (color_pick_parse_rgb(out, &packed)) {
                gui2_linux_shell_post_menu(host, GUI2_MENU_COLOR_PICKED, packed);
                return NULL;
            }
        }
        // Stop on user cancel (exit 0 with no color, or the picker's cancel exit code) and timeout;
        // fall through when hyprpicker or a broken backend fails to run.
        if (code == 0 || code == 124 || (cands[i].cancel_code > 0 && code == cands[i].cancel_code)) break;
    }
    gui2_linux_shell_post_menu(host, GUI2_MENU_COLOR_CANCELLED, 0);
    return NULL;
}

uint64_t switchblade_mac_pick_color(uint64_t h) {
    pthread_t th;
    if (pthread_create(&th, NULL, color_pick_thread, (void *)(uintptr_t)h) != 0) return 0;
    pthread_detach(th);
    return 1;
}

static pthread_mutex_t g_socr_mu = PTHREAD_MUTEX_INITIALIZER;
static char            g_socr_buf[32768];
static size_t          g_socr_len = 0;

typedef enum { SOCR_OK = 0, SOCR_CANCEL = 1, SOCR_ERR = 2 } SocrCapStatus;
typedef enum {
    SOCR_TOOL_GRIM,
    SOCR_TOOL_SPECTACLE,
    SOCR_TOOL_GNOME,
    SOCR_TOOL_FLAMESHOT,
    SOCR_TOOL_MAIM,
    SOCR_TOOL_SCROT,
    SOCR_TOOL_XFCE,
    SOCR_TOOL_IMPORT,
} SocrTool;

static void socr_finish(uint64_t host, const char *prefix, const char *msg) {
    pthread_mutex_lock(&g_socr_mu);
    if (msg && msg[0]) snprintf(g_socr_buf, sizeof(g_socr_buf), "%s%s", prefix, msg);
    else snprintf(g_socr_buf, sizeof(g_socr_buf), "%s", prefix);
    g_socr_len = strlen(g_socr_buf);
    pthread_mutex_unlock(&g_socr_mu);
    gui2_linux_shell_post_menu(host, GUI2_MENU_SCREEN_OCR_READY, 0);
}

static bool socr_file_nonempty(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0;
}

static bool socr_looks_cancelled(const char *msg) {
    return !msg[0] || strcasestr(msg, "cancel") != NULL || strcasestr(msg, "abort") != NULL;
}

static bool socr_tool_available(SocrTool t) {
    switch (t) {
        case SOCR_TOOL_GRIM:      return os_lin_has_cmd("grim") && os_lin_has_cmd("slurp");
        case SOCR_TOOL_SPECTACLE: return os_lin_has_cmd("spectacle");
        case SOCR_TOOL_GNOME:     return os_lin_has_cmd("gnome-screenshot");
        case SOCR_TOOL_FLAMESHOT: return os_lin_has_cmd("flameshot");
        case SOCR_TOOL_MAIM:      return os_lin_has_cmd("maim");
        case SOCR_TOOL_SCROT:     return os_lin_has_cmd("scrot");
        case SOCR_TOOL_XFCE:      return os_lin_has_cmd("xfce4-screenshooter");
        case SOCR_TOOL_IMPORT:    return os_lin_has_cmd("import");
    }
    return false;
}

static SocrCapStatus socr_run_file_tool(char *const argv[], const char *png_path, char *err, size_t err_sz) {
    char out[256] = { 0 };
    Gui2LinuxChildOpts opts = { .timeout_ms = 60000, .merge_stderr = true, .drain_to_eof = true };
    int code = 127;
    (void)gui2_linux_run_child(argv, &opts, out, sizeof(out), &code);
    os_lin_trim_clean(out);
    if (code == 0 && socr_file_nonempty(png_path)) return SOCR_OK;
    if (code == 0 || (code == 1 && socr_looks_cancelled(out))) return SOCR_CANCEL;
    snprintf(err, err_sz, "Screen capture failed (%s)", argv[0]);
    return SOCR_ERR;
}

static SocrCapStatus socr_run_tool(SocrTool t, const char *png_path, char *err, size_t err_sz) {
    unlink(png_path);
    if (t == SOCR_TOOL_GRIM) {
        char geom[256] = { 0 };
        char *slurp_argv[] = { (char *)"slurp", NULL };
        Gui2LinuxChildOpts sopts = { .timeout_ms = 60000, .merge_stderr = true, .drain_to_eof = true };
        int scode = 127;
        (void)gui2_linux_run_child(slurp_argv, &sopts, geom, sizeof(geom), &scode);
        os_lin_trim_clean(geom);
        if (scode != 0 || !geom[0]) {
            if (scode == 0 || (scode == 1 && socr_looks_cancelled(geom))) return SOCR_CANCEL;
            snprintf(err, err_sz, "Region selection failed (slurp unsupported on this compositor)");
            return SOCR_ERR;
        }
        char *grim_argv[] = { (char *)"grim", (char *)"-g", geom, (char *)png_path, NULL };
        Gui2LinuxChildOpts gopts = { .timeout_ms = 5000, .merge_stderr = false, .drain_to_eof = true };
        char sink[64];
        int gcode = 127;
        (void)gui2_linux_run_child(grim_argv, &gopts, sink, sizeof(sink), &gcode);
        if (gcode == 0 && socr_file_nonempty(png_path)) return SOCR_OK;
        snprintf(err, err_sz, "Screen capture failed (grim)");
        return SOCR_ERR;
    }
    if (t == SOCR_TOOL_FLAMESHOT) {
        const size_t cap = 16u * 1024u * 1024u + 1u;
        uint8_t *buf = (uint8_t *)malloc(cap);
        if (!buf) { snprintf(err, err_sz, "Out of memory during screen capture"); return SOCR_ERR; }
        char *argv[] = { (char *)"flameshot", (char *)"gui", (char *)"--raw", NULL };
        Gui2LinuxChildOpts opts = { .timeout_ms = 60000, .merge_stderr = false, .drain_to_eof = false };
        int code = 127;
        size_t n = gui2_linux_run_child(argv, &opts, (char *)buf, cap, &code);
        bool is_png = (code == 0 && n >= 24u && buf[0] == 0x89u && buf[1] == 'P' && buf[2] == 'N' && buf[3] == 'G');
        bool wrote = is_png && gui2_linux_write_private_bytes(png_path, buf, n);
        free(buf);
        if (wrote) return SOCR_OK;
        if (n == 0 && (code == 0 || code == 1)) return SOCR_CANCEL;
        snprintf(err, err_sz, "Screen capture failed (flameshot)");
        return SOCR_ERR;
    }
    char *a_spec[]  = { (char *)"spectacle", (char *)"-b", (char *)"-n", (char *)"-r", (char *)"-o", (char *)png_path, NULL };
    char *a_gnome[] = { (char *)"gnome-screenshot", (char *)"-a", (char *)"-f", (char *)png_path, NULL };
    char *a_maim[]  = { (char *)"maim", (char *)"-s", (char *)png_path, NULL };
    char *a_scrot[] = { (char *)"scrot", (char *)"-s", (char *)png_path, NULL };
    char *a_xfce[]  = { (char *)"xfce4-screenshooter", (char *)"-r", (char *)"-s", (char *)png_path, NULL };
    char *a_imp[]   = { (char *)"import", (char *)png_path, NULL };
    switch (t) {
        case SOCR_TOOL_SPECTACLE: return socr_run_file_tool(a_spec, png_path, err, err_sz);
        case SOCR_TOOL_GNOME:     return socr_run_file_tool(a_gnome, png_path, err, err_sz);
        case SOCR_TOOL_MAIM:      return socr_run_file_tool(a_maim, png_path, err, err_sz);
        case SOCR_TOOL_SCROT:     return socr_run_file_tool(a_scrot, png_path, err, err_sz);
        case SOCR_TOOL_XFCE:      return socr_run_file_tool(a_xfce, png_path, err, err_sz);
        case SOCR_TOOL_IMPORT:    return socr_run_file_tool(a_imp, png_path, err, err_sz);
        default: break;
    }
    return SOCR_ERR;
}

static SocrCapStatus socr_capture_region_for(const char *png_path, const char *label, char *err, size_t err_sz) {
    const char *wl = getenv("WAYLAND_DISPLAY");
    const char *st = getenv("XDG_SESSION_TYPE");
    const char *x11 = getenv("DISPLAY");
    const char *de = getenv("XDG_CURRENT_DESKTOP");
    bool is_wl = (wl && wl[0]) || (st && strcmp(st, "wayland") == 0);
    bool is_x11 = !is_wl && x11 && x11[0];
    if (!is_wl && !is_x11) {
        snprintf(err, err_sz, "%s needs an active Wayland or X11 display", label[0] == 's' ? "Screen capture" : label);
        return SOCR_ERR;
    }
    bool is_kde = de && strcasestr(de, "KDE") != NULL;
    bool is_gnome = de && (strcasestr(de, "GNOME") != NULL || strcasestr(de, "Unity") != NULL ||
                           strcasestr(de, "Pantheon") != NULL || strcasestr(de, "Budgie") != NULL);

    static const SocrTool kWlKde[]   = { SOCR_TOOL_SPECTACLE, SOCR_TOOL_FLAMESHOT, SOCR_TOOL_GRIM, SOCR_TOOL_GNOME };
    static const SocrTool kWlGnome[] = { SOCR_TOOL_GNOME, SOCR_TOOL_FLAMESHOT, SOCR_TOOL_SPECTACLE, SOCR_TOOL_GRIM };
    static const SocrTool kWlOther[] = { SOCR_TOOL_GRIM, SOCR_TOOL_SPECTACLE, SOCR_TOOL_GNOME, SOCR_TOOL_FLAMESHOT };
    static const SocrTool kX11[]     = { SOCR_TOOL_MAIM, SOCR_TOOL_SCROT, SOCR_TOOL_FLAMESHOT, SOCR_TOOL_SPECTACLE,
                                         SOCR_TOOL_GNOME, SOCR_TOOL_XFCE, SOCR_TOOL_IMPORT };
    const SocrTool *order = is_x11 ? kX11 : (is_kde ? kWlKde : (is_gnome ? kWlGnome : kWlOther));
    size_t count = is_x11 ? (sizeof(kX11) / sizeof(kX11[0])) : 4u;

    bool tried = false;
    for (size_t i = 0; i < count; i++) {
        if (!socr_tool_available(order[i])) continue;
        tried = true;
        SocrCapStatus rc = socr_run_tool(order[i], png_path, err, err_sz);
        if (rc != SOCR_ERR) return rc;
    }
    if (!tried) {
        if (is_x11) snprintf(err, err_sz, "Install maim, scrot, or flameshot for %s", label);
        else if (is_kde) snprintf(err, err_sz, "Install spectacle or flameshot for %s", label);
        else if (is_gnome) snprintf(err, err_sz, "Install gnome-screenshot or flameshot for %s", label);
        else snprintf(err, err_sz, "Install grim and slurp (or spectacle/gnome-screenshot) for %s", label);
    }
    return SOCR_ERR;
}

#include "os_linux_ocr.h"

static void *screen_ocr_thread(void *arg) {
    uint64_t host = (uint64_t)(uintptr_t)arg;
    if (!os_lin_has_cmd("tesseract")) {
        socr_finish(host, "ERROR\t", "Install tesseract to use Screen OCR");
        return NULL;
    }

    char tmp_dir[256] = "/tmp/switchblade-socr-XXXXXX";
    const char *rt = getenv("XDG_RUNTIME_DIR");
    if (rt && rt[0] == '/' && access(rt, W_OK | X_OK) == 0) {
        int tw = snprintf(tmp_dir, sizeof(tmp_dir), "%s/switchblade-socr-XXXXXX", rt);
        if (tw <= 0 || (size_t)tw >= sizeof(tmp_dir)) snprintf(tmp_dir, sizeof(tmp_dir), "/tmp/switchblade-socr-XXXXXX");
    }
    if (mkdtemp(tmp_dir) == NULL) {
        socr_finish(host, "ERROR\t", "Could not create temporary directory for Screen OCR");
        return NULL;
    }
    (void)chmod(tmp_dir, 0700);
    char png_path[320];
    snprintf(png_path, sizeof(png_path), "%s/crop.png", tmp_dir);

    char err[256] = { 0 };
    SocrCapStatus cap_rc = socr_capture_region_for(png_path, "Screen OCR", err, sizeof(err));
    if (cap_rc != SOCR_OK) {
        unlink(png_path);
        rmdir(tmp_dir);
        if (cap_rc == SOCR_CANCEL) socr_finish(host, "CANCEL\n", NULL);
        else socr_finish(host, "ERROR\t", err[0] ? err : "Screen capture failed");
        return NULL;
    }

    char lang_spec[OS_LIN_OCR_SPEC_CAP] = { 0 };
    bool have_langs = os_lin_ocr_detect_langs(lang_spec, sizeof(lang_spec), NULL);
    char raw[30000] = { 0 };
    char *tess_argv[6] = { (char *)"tesseract", png_path, (char *)"stdout", NULL, NULL, NULL };
    if (have_langs) { tess_argv[3] = (char *)"-l"; tess_argv[4] = lang_spec; }
    Gui2LinuxChildOpts tess_opts = { .timeout_ms = 10000, .merge_stderr = false, .drain_to_eof = true };
    int tess_code = 127;
    size_t n = gui2_linux_run_child(tess_argv, &tess_opts, raw, sizeof(raw), &tess_code);
    unlink(png_path);
    rmdir(tmp_dir);
    if (tess_code != 0) {
        socr_finish(host, "ERROR\t", "Tesseract failed; check that OCR language data is installed");
        return NULL;
    }

    while (n > 0 && (raw[n - 1] == '\n' || raw[n - 1] == '\r' || raw[n - 1] == ' ')) raw[--n] = 0;
    if (n == 0) socr_finish(host, "EMPTY\n", NULL);
    else socr_finish(host, "OK\t", raw);
    return NULL;
}

uint64_t switchblade_mac_screen_ocr(uint64_t host) {
    pthread_t th;
    if (pthread_create(&th, NULL, screen_ocr_thread, (void *)(uintptr_t)host) != 0) return 0;
    pthread_detach(th);
    return 1;
}

uint64_t switchblade_mac_screen_ocr_read(uint64_t host, uint8_t *b, uint64_t c) {
    (void)host;
    if (!b || c == 0) return 0;
    pthread_mutex_lock(&g_socr_mu);
    size_t n = gui2_linux_utf8_floor((const uint8_t *)g_socr_buf, g_socr_len, (size_t)c);
    if (n > 0) memcpy(b, g_socr_buf, n);
    g_socr_len = 0;
    pthread_mutex_unlock(&g_socr_mu);
    return (uint64_t)n;
}

#include "os_linux_capture.h"

uint64_t switchblade_mac_screen_capture(uint64_t host, uint64_t mode, const uint8_t *dir, uint64_t dir_len) {
    return scap_start(host, mode, dir, dir_len);
}

uint64_t switchblade_mac_screen_capture_read(uint64_t host, uint8_t *b, uint64_t c) {
    (void)host;
    return scap_read(b, c);
}

#include "os_linux_ocr_image.h"

uint64_t switchblade_mac_translate_available(void) {
    return 0u;
}

uint64_t switchblade_mac_translate_request(
    uint64_t host, uint64_t seq,
    const uint8_t *src, uint64_t src_len,
    const uint8_t *dst, uint64_t dst_len,
    const uint8_t *text, uint64_t text_len) {
    (void)host; (void)seq; (void)src; (void)src_len;
    (void)dst; (void)dst_len; (void)text; (void)text_len;
    return 0u;
}

uint64_t switchblade_mac_translate_read(uint64_t host, uint8_t *buf, uint64_t cap) {
    (void)host; (void)buf; (void)cap;
    return 0u;
}
