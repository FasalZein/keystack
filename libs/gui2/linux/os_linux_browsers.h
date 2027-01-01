// Which installed apps open https addresses, by their .desktop files: to the desktop, those are the browsers.
// Included by os_linux_apps.c. A window tells only a class, so each browser gives every name it may use.
typedef struct {
    char   text[16384];
    size_t len;
    bool   full;
} BrowserList;

static void browser_add(BrowserList *b, const char *name, size_t n) {
    static const char tag[] = "BROWSER\t";
    if (n == 0u) return;
    if (b->len + sizeof(tag) + n > sizeof(b->text)) { b->full = true; return; }
    memcpy(b->text + b->len, tag, sizeof(tag) - 1u);
    b->len += sizeof(tag) - 1u;
    for (size_t i = 0u; i < n; i++) b->text[b->len++] = (unsigned char)name[i] < 0x20u ? ' ' : name[i];
    b->text[b->len++] = '\n';
}

// The program of an Exec line, past "env" and its settings, without its folder.
static void browser_add_exec(BrowserList *b, const char *s) {
    for (;;) {
        while (*s == ' ' || *s == '"') s++;
        size_t n = strcspn(s, " \"");
        if (n == 0u) return;
        size_t from = n;
        while (from > 0u && s[from - 1u] != '/') from--;
        if (!memchr(s, '=', n) && !(n - from == 3u && memcmp(s + from, "env", 3u) == 0)) {
            browser_add(b, s + from, n - from);
            return;
        }
        s += n;
    }
}

static bool browser_opens_https(const char *types) {
    static const char want[] = "x-scheme-handler/https";
    for (const char *p = types; *p;) {
        size_t n = strcspn(p, ";");
        if (n == sizeof(want) - 1u && memcmp(p, want, n) == 0) return true;
        p += n;
        if (*p) p++;
    }
    return false;
}

static bool browser_visit(const char *full, const char *file_id, size_t file_id_len, const struct stat *st, void *ud) {
    (void)st;
    BrowserList *b = (BrowserList *)ud;
    FILE *f = fopen(full, "r");
    if (!f) { b->full = true; return false; }
    // A browser's MimeType line can be longer than any fixed buffer.
    char *line = NULL;
    size_t cap = 0u;
    bool in_entry = false, https = false;
    char cls[128] = { 0 }, flatpak[256] = { 0 }, exec[512] = { 0 };
    ssize_t got;
    while ((got = getline(&line, &cap, f)) > 0) {
        while (got > 0 && (line[got - 1] == '\n' || line[got - 1] == '\r')) line[--got] = 0;
        if (line[0] == '[') { in_entry = strcmp(line, "[Desktop Entry]") == 0; continue; }
        const char *key = NULL, *val = NULL;
        if (!in_entry || !gui2_linux_desktop_split_kv(line, &key, &val)) continue;
        if (strcmp(key, "MimeType") == 0) https = browser_opens_https(val);
        else if (strcmp(key, "StartupWMClass") == 0) snprintf(cls, sizeof(cls), "%s", val);
        else if (strcmp(key, "X-Flatpak") == 0) snprintf(flatpak, sizeof(flatpak), "%s", val);
        else if (strcmp(key, "Exec") == 0) snprintf(exec, sizeof(exec), "%s", val);
    }
    free(line);
    fclose(f);
    if (!https) return true;
    browser_add(b, file_id, file_id_len > 8u ? file_id_len - 8u : 0u);
    browser_add(b, cls, strlen(cls));
    browser_add(b, flatpak, strlen(flatpak));
    browser_add_exec(b, exec);
    return !b->full;
}

// "BROWSER\t<name>" lines and a closing "BROWSERS", or nothing without a whole answer. Asked once and kept.
// Reads files: call it on a worker.
size_t gui2_linux_browsers(char *out, size_t cap) {
    static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    static BrowserList kept;
    static const char end[] = "BROWSERS\n";
    pthread_mutex_lock(&lock);
    if (kept.len == 0u) {
        Gui2LinuxAppDir dirs[GUI2_LINUX_MAX_APP_DIRS];
        int n = gui2_linux_collect_app_dirs(NULL, true, dirs, GUI2_LINUX_MAX_APP_DIRS);
        for (int i = 0; i < n && !kept.full; i++) (void)os_lin_walk_desktop_dir(dirs[i].dir, browser_visit, &kept);
        if (kept.full) { kept.len = 0u; kept.full = false; }
    }
    size_t len = kept.len ? kept.len + sizeof(end) - 1u : 0u;
    if (len > cap) len = 0u;
    if (len) {
        memcpy(out, kept.text, kept.len);
        memcpy(out + kept.len, end, sizeof(end) - 1u);
    }
    pthread_mutex_unlock(&lock);
    return len;
}
