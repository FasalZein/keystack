// Linux primary-selection capture for AI Commands, Translate, and {selection} (#747).
// Included at the bottom of os_linux_clip.c so it reuses pick_clip_read_backend,
// clip_parse_types, clip_latin1_to_utf8, and os_linux_paste.h app-id helpers while
// keeping os_linux_clip.c and os_linux.c under the 800-line cap.
//
// Reads ONLY the PRIMARY selection (Wayland `wl-paste --primary`, X11 `xclip -o -selection
// primary`). Never touches CLIPBOARD or g_clip_snap, never sends synthetic Ctrl+C, and fails
// closed when only `xsel` is installed because xsel cannot query X11 TARGETS to verify MIME
// types or password-manager concealment markers.
#pragma once

// Matches macOS SWITCHBLADE_AX_SEL_CAP (16 KiB) and fits inside HostReadOp.AxReadContext (20 KiB).
#ifndef OS_LIN_SEL_MAX_BYTES
#define OS_LIN_SEL_MAX_BYTES 16384u
#endif

#ifndef OS_LIN_SEL_TIMEOUT_MS
#define OS_LIN_SEL_TIMEOUT_MS 200
#endif

// Wire status codes matching macOS AxResult and ContextAttachment.parse_wire in src/chat/chat.blood.
enum {
    OS_LIN_AX_NONE       = 0,
    OS_LIN_AX_PENDING    = 1,
    OS_LIN_AX_READY      = 2,
    OS_LIN_AX_EMPTY      = 3,
    OS_LIN_AX_SECURE     = 4,
    OS_LIN_AX_TIMEOUT    = 6,
    OS_LIN_AX_INCOMPLETE = 10,
    OS_LIN_AX_TOO_LARGE  = 11,
};

typedef struct {
    uint64_t host;
    uint64_t seq;
    uint8_t  status;
    char     app_id[128];
    char     app_name[128];
    uint64_t pid;
    uint64_t window_id;
    size_t   sel_len;
    uint8_t  sel[OS_LIN_SEL_MAX_BYTES + 1u];
} OsLinSelSnap;

typedef struct {
    uint64_t host;
    uint64_t seq;
} OsLinSelJob;

static pthread_mutex_t g_sel_mu = PTHREAD_MUTEX_INITIALIZER;
static OsLinSelSnap    g_sel    = { 0 }; // host == 0 until the selection part opts in
static pthread_mutex_t g_sel_io = PTHREAD_MUTEX_INITIALIZER;

uint64_t ks_set_selection(uint64_t host, uint64_t enabled) {
    if (!host || (enabled && gui2_linux_shell_is_headless(host))) return 0;
    pthread_mutex_lock(&g_sel_mu);
    uint64_t owner = enabled ? host : 0;
    bool changed = g_sel.host != owner && (enabled || g_sel.host == host);
    if (changed) {
        // Never reuse a pending worker's ticket after disable/re-enable on the same host.
        uint64_t seq = g_sel.seq + 1u;
        explicit_bzero(&g_sel, sizeof(g_sel));
        g_sel.host = owner;
        g_sel.seq = seq;
    }
    pthread_mutex_unlock(&g_sel_mu);
    if (changed) {
        // Drain at most the current bounded helper. Workers queued behind it must recheck
        // the ticket before starting any further PRIMARY operation.
        pthread_mutex_lock(&g_sel_io);
        pthread_mutex_unlock(&g_sel_io);
    }
    return 1;
}

static size_t os_lin_sel_run(const OsLinSelSnap *snap, char *const argv[],
                             const Gui2LinuxChildOpts *opts, char *buf, size_t cap, int *code) {
    pthread_mutex_lock(&g_sel_io);
    pthread_mutex_lock(&g_sel_mu);
    bool current = g_sel.host == snap->host && g_sel.seq == snap->seq;
    pthread_mutex_unlock(&g_sel_mu);
    size_t n = current ? gui2_linux_run_child(argv, opts, buf, cap, code) : 0;
    pthread_mutex_unlock(&g_sel_io);
    return n;
}

// Case-insensitive match against known password-manager app_id / WM_CLASS values. A name ending in
// ".*" stands for itself and everything below it. The same list, name by name, as the Linux arm of
// default_clip_ignored_apps_for() in src/clipboard/clip_policy.blood; a test there compares them.
static bool os_lin_sel_is_password_manager(const char *app_id) {
    if (!app_id || !app_id[0]) return false;
    size_t len = os_lin_strip_desktop_suffix(app_id);
    static const char *const kPasswordManagers[] = {
        "1password", "1password7", "1password8", "1password-beta", "com.1password.*", "com.agilebits.*",
        "bitwarden", "com.bitwarden.*",
        "keepass", "keepass2", "keepassxc", "keepassxc-proxy", "org.keepassxc.*",
        "deadbolt", "anomaly.deadbolt.*", "ly.anoma.deadbolt.*",
        "com.anomaly.deadbolt.*", "com.kitlangton.deadbolt.*",
        "protonpass", "proton-pass", "me.proton.pass.*",
        "enpass", "in.sinew.enpass.*",
        "dashlane", "com.dashlane.*", "lastpass", "com.lastpass.*",
        "nordpass", "com.nordpass.*", "com.nordsec.nordpass.*",
        "keeper", "keepersecurity", "com.keepersecurity.*",
        "roboform", "stickypassword", "sticky_password", "passwords", "buttercup", "pw.buttercup.*", "pass",
        "org.gnome.world.secrets",
        "seahorse", "org.gnome.seahorse.application",
        "kwalletmanager", "kwalletmanager5", "org.kde.kwalletmanager", "org.kde.kwalletmanager5",
    };
    for (size_t i = 0; i < sizeof(kPasswordManagers) / sizeof(kPasswordManagers[0]); i++) {
        const char *name = kPasswordManagers[i];
        size_t n = strlen(name);
        bool below = n > 2u && strcmp(name + n - 2u, ".*") == 0;
        if (below) n -= 2u;
        if (len < n || strncasecmp(app_id, name, n) != 0) continue;
        if (len == n || (below && app_id[n] == '.')) return true;
    }
    return false;
}

// X11: PRIMARY belongs to whichever window selected text last, so text counts as selected only
// when its owner belongs to the same X client as the window the launcher opened over (the owner
// is often a hidden helper window of that client). Another owner, no owner or an unknown active
// window means nothing selected. Returns true outside X11, where no owner is reported.
static bool os_lin_sel_owner_is_target(uint64_t active_window) {
    uint64_t owner = 0u, mask = 0u;
    int rc = os_lin_x11_primary_owner(&owner, &mask);
    if (rc < 0) return true;
    if (rc == 0 || owner == 0u || mask == 0u || active_window == 0u) return false;
    return (owner & ~mask) == (active_window & ~mask);
}

// Strict RFC 3629 UTF-8 validation (rejects overlongs, surrogates, > U+10FFFF, truncated
// trailing sequences, and embedded NUL bytes).
static bool os_lin_sel_utf8_valid(const uint8_t *s, size_t n) {
    size_t i = 0;
    while (i < n) {
        uint8_t b0 = s[i];
        if (b0 == 0x00u) return false;
        if (b0 < 0x80u) { i += 1u; continue; }
        if (b0 >= 0xC2u && b0 <= 0xDFu) {
            if (n - i < 2u || (s[i + 1u] & 0xC0u) != 0x80u) return false;
            i += 2u;
        } else if (b0 == 0xE0u) {
            if (n - i < 3u || s[i + 1u] < 0xA0u || s[i + 1u] > 0xBFu ||
                (s[i + 2u] & 0xC0u) != 0x80u) return false;
            i += 3u;
        } else if ((b0 >= 0xE1u && b0 <= 0xECu) || (b0 >= 0xEEu && b0 <= 0xEFu)) {
            if (n - i < 3u || (s[i + 1u] & 0xC0u) != 0x80u ||
                (s[i + 2u] & 0xC0u) != 0x80u) return false;
            i += 3u;
        } else if (b0 == 0xEDu) {
            if (n - i < 3u || s[i + 1u] < 0x80u || s[i + 1u] > 0x9Fu ||
                (s[i + 2u] & 0xC0u) != 0x80u) return false;
            i += 3u;
        } else if (b0 == 0xF0u) {
            if (n - i < 4u || s[i + 1u] < 0x90u || s[i + 1u] > 0xBFu ||
                (s[i + 2u] & 0xC0u) != 0x80u || (s[i + 3u] & 0xC0u) != 0x80u) return false;
            i += 4u;
        } else if (b0 >= 0xF1u && b0 <= 0xF3u) {
            if (n - i < 4u || (s[i + 1u] & 0xC0u) != 0x80u ||
                (s[i + 2u] & 0xC0u) != 0x80u || (s[i + 3u] & 0xC0u) != 0x80u) return false;
            i += 4u;
        } else if (b0 == 0xF4u) {
            if (n - i < 4u || s[i + 1u] < 0x80u || s[i + 1u] > 0x8Fu ||
                (s[i + 2u] & 0xC0u) != 0x80u || (s[i + 3u] & 0xC0u) != 0x80u) return false;
            i += 4u;
        } else {
            return false;
        }
    }
    return true;
}

// Inspect offered MIME types / X11 TARGETS for PRIMARY only (never uses g_clip_snap).
// Returns false on timeout, empty/error, or a truncated TARGETS list (fail closed so a
// trailing concealment marker can never be missed).
static bool os_lin_sel_inspect_primary(const OsLinSelSnap *snap, ClipBackend be, ClipTypesSnap *out, bool *out_timeout) {
    memset(out, 0, sizeof(*out));
    *out_timeout = false;
    char *argv_wl[] = { (char *)"wl-paste", (char *)"--primary", (char *)"--list-types", NULL };
    char *argv_xc[] = { (char *)"xclip", (char *)"-o", (char *)"-selection", (char *)"primary",
                        (char *)"-t", (char *)"TARGETS", NULL };
    char *const *argv = (be == CLIP_BACKEND_WL) ? argv_wl
                      : (be == CLIP_BACKEND_XCLIP ? argv_xc : NULL);
    if (!argv) return false;

    char lbuf[4096];
    Gui2LinuxChildOpts opts = {
        .timeout_ms = OS_LIN_SEL_TIMEOUT_MS,
        .merge_stderr = false,
        .drain_to_eof = false,
    };
    int code = 127;
    size_t ln = os_lin_sel_run(snap, argv, &opts, lbuf, sizeof(lbuf), &code);
    if (code == 124) {
        *out_timeout = true;
        return false;
    }
    if (ln + 1u >= sizeof(lbuf) || memchr(lbuf, 0, ln)) return false;
    if (ln == 0 || code != 0) {
        if (ln == 0 && (code == 0 || code == 1)) out->empty = true;
        return false;
    }
    clip_parse_types(lbuf, out);
    return out->valid;
}

static void os_lin_sel_read_primary(OsLinSelSnap *snap) {
    snap->status = OS_LIN_AX_EMPTY;
    snap->sel_len = 0;
    snap->sel[0] = '\0';

    OsLinActiveTarget act = { 0 };
    if (os_lin_active_target(&act)) {
        os_lin_trim_clean(act.app_id);
        os_lin_trim_clean(act.app_name);
        if (os_lin_target_is_self(&act)) {
            snap->app_id[0] = '\0';
            snap->app_name[0] = '\0';
            snap->pid = 0u;
            snap->window_id = 0u;
        } else {
            snprintf(snap->app_id, sizeof(snap->app_id), "%s", act.app_id);
            snprintf(snap->app_name, sizeof(snap->app_name), "%s", act.app_name);
            snap->pid = act.pid;
            snap->window_id = act.window_id;
        }
    } else {
        snap->app_id[0] = '\0';
        snap->app_name[0] = '\0';
        snap->pid = 0u;
        snap->window_id = 0u;
    }
    if (os_lin_sel_is_password_manager(snap->app_id) ||
        os_lin_sel_is_password_manager(snap->app_name)) {
        snap->status = OS_LIN_AX_SECURE;
        return;
    }
    if (!os_lin_sel_owner_is_target(snap->window_id)) return;

    ClipBackend be = pick_clip_read_backend();
    if (be == CLIP_BACKEND_NONE) return;

    ClipTypesSnap types;
    bool timed_out = false;
    if (!os_lin_sel_inspect_primary(snap, be, &types, &timed_out)) {
        snap->status = timed_out ? OS_LIN_AX_TIMEOUT : OS_LIN_AX_EMPTY;
        return;
    }
    if (types.concealed) {
        snap->status = OS_LIN_AX_SECURE;
        return;
    }
    if (!types.has_text || !types.text_type[0]) return;

    char *argv_wl[] = { (char *)"wl-paste", (char *)"--primary", (char *)"--no-newline",
                        (char *)"--type", types.text_type, NULL };
    char *argv_xc[] = { (char *)"xclip", (char *)"-o", (char *)"-selection", (char *)"primary",
                        (char *)"-t", types.text_type, NULL };
    char *const *argv = (be == CLIP_BACKEND_WL) ? argv_wl : argv_xc;

    // One sentinel byte past OS_LIN_SEL_MAX_BYTES plus NUL distinguishes exact-fit from oversize.
    const size_t raw_cap = (size_t)OS_LIN_SEL_MAX_BYTES + 2u;
    uint8_t *raw = (uint8_t *)malloc(raw_cap);
    if (!raw) return;

    Gui2LinuxChildOpts opts = {
        .timeout_ms = OS_LIN_SEL_TIMEOUT_MS,
        .merge_stderr = false,
        .drain_to_eof = false,
    };
    int code = 127;
    size_t got = os_lin_sel_run(snap, argv, &opts, (char *)raw, raw_cap, &code);
    if (code == 124) {
        snap->status = OS_LIN_AX_TIMEOUT;
        goto done;
    }
    if (got > (size_t)OS_LIN_SEL_MAX_BYTES) {
        snap->status = OS_LIN_AX_TOO_LARGE;
        goto done;
    }
    if (code != 0) goto done;

    // TOCTOU guard: re-check PRIMARY targets so a concealed selection published during the read
    // is discarded instead of surfaced.
    ClipTypesSnap after;
    bool after_timeout = false;
    if (!os_lin_sel_inspect_primary(snap, be, &after, &after_timeout)) {
        snap->status = after_timeout ? OS_LIN_AX_TIMEOUT : OS_LIN_AX_EMPTY;
        goto done;
    }
    if (after.concealed) {
        snap->status = OS_LIN_AX_SECURE;
        goto done;
    }
    // The owner may have changed during the read: drop text another window published meanwhile.
    if (got == 0 || !os_lin_sel_owner_is_target(snap->window_id)) goto done;

    if (strcmp(types.text_type, "STRING") == 0) {
        if (memchr(raw, 0, got) != NULL) {
            snap->status = OS_LIN_AX_INCOMPLETE;
            goto done;
        }
        bool conv_trunc = false;
        size_t n = clip_latin1_to_utf8(raw, got, snap->sel, (size_t)OS_LIN_SEL_MAX_BYTES, &conv_trunc);
        if (conv_trunc) {
            explicit_bzero(snap->sel, sizeof(snap->sel));
            snap->status = OS_LIN_AX_TOO_LARGE;
        } else if (n > 0) {
            snap->sel[n] = '\0';
            snap->sel_len = n;
            snap->status = OS_LIN_AX_READY;
        }
    } else if (!os_lin_sel_utf8_valid(raw, got)) {
        snap->status = OS_LIN_AX_INCOMPLETE;
    } else {
        memcpy(snap->sel, raw, got);
        snap->sel[got] = '\0';
        snap->sel_len = got;
        snap->status = OS_LIN_AX_READY;
    }

done:
    explicit_bzero(raw, raw_cap);
    free(raw);
}

static void *os_lin_sel_worker(void *arg) {
    OsLinSelJob *job = (OsLinSelJob *)arg;
    uint64_t host = job->host;
    uint64_t seq = job->seq;
    free(job);

    OsLinSelSnap *snap = (OsLinSelSnap *)calloc(1, sizeof(*snap));
    if (!snap) {
        pthread_mutex_lock(&g_sel_mu);
        bool current = (g_sel.host == host && g_sel.seq == seq);
        if (current) g_sel.status = OS_LIN_AX_EMPTY;
        pthread_mutex_unlock(&g_sel_mu);
        if (current) gui2_linux_shell_post_menu(host, GUI2_MENU_CONTEXT_READY, 0);
        return NULL;
    }
    snap->host = host;
    snap->seq = seq;
    os_lin_sel_read_primary(snap);

    pthread_mutex_lock(&g_sel_mu);
    bool current = (g_sel.host == host && g_sel.seq == seq);
    if (current) {
        explicit_bzero(&g_sel, sizeof(g_sel));
        g_sel = *snap;
    }
    pthread_mutex_unlock(&g_sel_mu);

    explicit_bzero(snap, sizeof(*snap));
    free(snap);
    if (current) gui2_linux_shell_post_menu(host, GUI2_MENU_CONTEXT_READY, 0);
    return NULL;
}

uint64_t switchblade_mac_ai_capture_selection(uint64_t host) {
    if (host == 0uLL || gui2_linux_shell_is_headless(host)) return 0;
    OsLinSelJob *job = (OsLinSelJob *)malloc(sizeof(*job));
    if (!job) return 0;

    pthread_mutex_lock(&g_sel_mu);
    if (g_sel.host != host) {
        pthread_mutex_unlock(&g_sel_mu);
        free(job);
        return 0;
    }
    uint64_t seq = g_sel.seq + 1uLL;
    if (seq == 0uLL) seq = 1uLL;
    explicit_bzero(&g_sel, sizeof(g_sel));
    g_sel.host = host;
    g_sel.seq = seq;
    g_sel.status = OS_LIN_AX_PENDING;
    pthread_mutex_unlock(&g_sel_mu);

    job->host = host;
    job->seq = seq;
    pthread_t th;
    if (pthread_create(&th, NULL, os_lin_sel_worker, job) != 0) {
        free(job);
        pthread_mutex_lock(&g_sel_mu);
        if (g_sel.host == host && g_sel.seq == seq) g_sel.status = OS_LIN_AX_NONE;
        pthread_mutex_unlock(&g_sel_mu);
        return 0;
    }
    pthread_detach(th);
    return seq;
}

uint64_t switchblade_mac_ax_read_context(uint64_t host, uint8_t *buf, uint64_t cap) {
    if (host == 0uLL || !buf || cap == 0uLL || gui2_linux_shell_is_headless(host)) return 0;
    pthread_mutex_lock(&g_sel_mu);
    if (g_sel.host != host || g_sel.status == OS_LIN_AX_NONE) {
        pthread_mutex_unlock(&g_sel_mu);
        return 0;
    }
    size_t sel_len = (g_sel.status == OS_LIN_AX_READY) ? g_sel.sel_len : 0u;
    int hdr_len = snprintf(
        (char *)buf,
        (size_t)cap,
        "%u\t0\t%s\t%s\t\t\t%zu\t%llu\n",
        (unsigned)g_sel.status,
        g_sel.app_name,
        g_sel.app_id,
        sel_len,
        (unsigned long long)g_sel.seq
    );
    uint64_t total = 0;
    if (hdr_len > 0 && (uint64_t)hdr_len < cap) {
        total = (uint64_t)hdr_len;
        if (sel_len > 0u) {
            size_t copy_n = gui2_linux_utf8_floor(g_sel.sel, sel_len, (size_t)(cap - total));
            if (copy_n > 0u) memcpy(buf + total, g_sel.sel, copy_n);
            total += (uint64_t)copy_n;
        }
    }
    pthread_mutex_unlock(&g_sel_mu);
    return total;
}
