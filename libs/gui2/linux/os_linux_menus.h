// Optional libatspi. Search just the requested application's published menu bar,
// not document text or global input. Re-walk the exact indices AND labels to press.
#include <dlfcn.h>
#include <inttypes.h>

typedef struct {
    int (*init)(void);
    void (*set_timeout)(int, int);
    void *(*get_desktop)(int);
    unsigned (*accessible_get_process_id)(void *, void **);
    int (*accessible_get_child_count)(void *, void **);
    void *(*accessible_get_child_at_index)(void *, int, void **);
    char *(*accessible_get_role_name)(void *, void **);
    char *(*accessible_get_name)(void *, void **);
    void *(*accessible_get_state_set)(void *);
    int (*state_set_contains)(void *, int);
    void *(*accessible_get_action_iface)(void *);
    int (*action_get_n_actions)(void *, void **);
    char *(*action_get_action_name)(void *, int, void **);
    int (*action_do_action)(void *, int, void **);
    void (*unref)(void *);
    void (*release)(void *);
} LinuxMenuApi;

static LinuxMenuApi mi;
static pthread_once_t mi_once = PTHREAD_ONCE_INIT;
static bool mi_loaded;
static void linux_menu_load(void) {
    void *lib = dlopen("libatspi.so.0", RTLD_LOCAL | RTLD_LAZY);
    if (!lib) return;
#define MI_LOAD(f) do { mi.f = dlsym(lib, "atspi_" #f); if (!mi.f) return; } while (0)
    MI_LOAD(init); MI_LOAD(set_timeout); MI_LOAD(get_desktop);
    MI_LOAD(accessible_get_process_id); MI_LOAD(accessible_get_child_count);
    MI_LOAD(accessible_get_child_at_index); MI_LOAD(accessible_get_role_name);
    MI_LOAD(accessible_get_name); MI_LOAD(accessible_get_state_set); MI_LOAD(state_set_contains);
    MI_LOAD(accessible_get_action_iface); MI_LOAD(action_get_n_actions);
    MI_LOAD(action_get_action_name); MI_LOAD(action_do_action);
#undef MI_LOAD
    mi.unref = dlsym(lib, "g_object_unref");
    mi.release = dlsym(lib, "g_free");
    mi_loaded = mi.unref && mi.release;
}

typedef struct {
    uint64_t host, pid, walk, deadline;
    unsigned visited, leaves;
    bool pressed;
    const char *press;
    char bytes[262144];
    size_t len;
} LinuxMenu;

static pthread_mutex_t mi_lock = PTHREAD_MUTEX_INITIALIZER;
static LinuxMenu mi_result;
static bool mi_busy;

static bool linux_menu_next(LinuxMenu *m) {
    return !m->pressed && m->visited++ < 1536 && m->leaves < 1024 && os_lin_mono_ns() < m->deadline;
}

// ATSPI_STATE_ENABLED and ATSPI_STATE_SENSITIVE must both still be set at invocation.
static bool linux_menu_action(void *node, bool invoke) {
    void *states = mi.accessible_get_state_set(node);
    if (!states) return false;
    bool enabled = mi.state_set_contains(states, 8) && mi.state_set_contains(states, 24);
    mi.unref(states);
    if (!enabled) return false;
    void *action = mi.accessible_get_action_iface(node);
    if (!action) return false;
    int count = mi.action_get_n_actions(action, NULL);
    bool ok = false;
    for (int i = 0; i < count && i < 16; i++) {
        char *name = mi.action_get_action_name(action, i, NULL);
        if (!name) continue;
        bool activate = !strcasecmp(name, "activate") || !strcasecmp(name, "click") || !strcasecmp(name, "press");
        mi.release(name);
        if (!activate) continue;
        ok = !invoke || mi.action_do_action(action, i, NULL);
        break;
    }
    mi.unref(action);
    return ok;
}

static void linux_menu_walk(LinuxMenu *m, void *parent, int level, int depth, const char *indices, const char *labels) {
    if (level > 12 || depth > 8) return;
    int count = mi.accessible_get_child_count(parent, NULL);
    for (int i = 0; i < count && linux_menu_next(m); i++) {
        void *node = mi.accessible_get_child_at_index(parent, i, NULL);
        if (!node) continue;
        char *role = mi.accessible_get_role_name(node, NULL);
        if (role && depth < 0) {
            if (!strcmp(role, "menu bar")) linux_menu_walk(m, node, level + 1, 0, "", "");
            else if (!strcmp(role, "frame") || !strcmp(role, "panel") || !strcmp(role, "root pane") ||
                     !strcmp(role, "filler") || !strcmp(role, "window")) {
                linux_menu_walk(m, node, level + 1, -1, "", "");
            }
        } else if (role && (!strcmp(role, "menu") || !strcmp(role, "menu item") ||
                            !strcmp(role, "check menu item") || !strcmp(role, "radio menu item"))) {
            char *name = mi.accessible_get_name(node, NULL);
            if (name && *name && !strpbrk(name, "\r\n\t") && strlen(name) <= 255) {
                char path[160], titles[2304];
                int pn = snprintf(path, sizeof(path), "%s%s%d", indices, depth ? "." : "", i);
                int tn = snprintf(titles, sizeof(titles), "%s\t%s", labels, name);
                bool branch = mi.accessible_get_child_count(node, NULL) > 0;
                if (pn > 0 && pn < (int)sizeof(path) && tn > 0 && tn < (int)sizeof(titles)) {
                    if (m->press) {
                        if (!branch && !strncmp(m->press, path, (size_t)pn) && !strcmp(m->press + pn, titles)) {
                            m->pressed = linux_menu_action(node, true);
                        }
                    } else {
                        size_t left = sizeof(m->bytes) - m->len;
                        int n = branch ? snprintf(m->bytes + m->len, left, "P\t%d\t%d\t%s\n", depth, i, name)
                                       : snprintf(m->bytes + m->len, left, "I\t%d\t%d\t%d\t0\t\t%s\n", depth, i, linux_menu_action(node, false), name);
                        if (n > 0 && (size_t)n < left) m->len += (size_t)n;
                        else m->visited = 1536;
                    }
                    if (branch) linux_menu_walk(m, node, level + 1, depth + 1, path, titles);
                    else m->leaves++;
                }
            }
            mi.release(name);
        }
        mi.release(role);
        mi.unref(node);
    }
}

static void linux_menu_scan(LinuxMenu *m) {
    if (mi.init() > 1) return;
    mi.set_timeout(200, 300);
    m->deadline = os_lin_mono_ns() + (m->press ? 350000000u : 2500000000u);
    void *root = mi.get_desktop(0);
    if (!root) return;
    int apps = mi.accessible_get_child_count(root, NULL);
    for (int i = 0; i < apps && linux_menu_next(m); i++) {
        void *app = mi.accessible_get_child_at_index(root, i, NULL);
        if (!app) continue;
        bool match = mi.accessible_get_process_id(app, NULL) == m->pid;
        // A PID alone cannot safely distinguish menus of two top-level frames.
        if (match && mi.accessible_get_child_count(app, NULL) == 1) linux_menu_walk(m, app, 0, -1, "", "");
        mi.unref(app);
        if (match) break;
    }
    mi.unref(root);
}

static void *linux_menu_thread(void *arg) {
    LinuxMenu *m = arg;
    m->len = (size_t)snprintf(m->bytes, sizeof(m->bytes), "MENU_ITEMS_V1\t%" PRIu64 "\tatspi.%" PRIu64 "\tApplication\t\t0\t%" PRIu64 "\n", m->pid, m->pid, m->walk);
    linux_menu_scan(m);
    uint64_t host = m->host;
    pthread_mutex_lock(&mi_lock);
    mi_result = *m;
    mi_busy = false;
    pthread_mutex_unlock(&mi_lock);
    free(m);
    gui2_linux_shell_post_menu(host, SWITCHBLADE_MENU_MENU_ITEMS_READY, 0);
    return NULL;
}

uint64_t switchblade_mac_menu_items_request(uint64_t host, uint64_t pid, uint64_t prefetch, uint8_t *b, uint64_t cap) {
    if (!host || !pid || pid == (uint64_t)getpid() || prefetch || !b || !cap || gui2_linux_shell_is_headless(host)) return 0;
    pthread_once(&mi_once, linux_menu_load);
    if (!mi_loaded) return 0;
    pthread_mutex_lock(&mi_lock);
    if (mi_busy) { pthread_mutex_unlock(&mi_lock); return 0; }
    uint64_t walk = mi_result.walk + 1;
    int n = snprintf((char *)b, cap, "OK\t%" PRIu64 "\tatspi.%" PRIu64 "\tApplication\t\t%" PRIu64, pid, pid, walk);
    LinuxMenu *m = calloc(1, sizeof(*m));
    if (m && n > 0 && (size_t)n < cap) {
        m->host = host; m->pid = pid; m->walk = walk;
        pthread_t thread;
        if (!pthread_create(&thread, NULL, linux_menu_thread, m)) {
            mi_busy = true;
            pthread_detach(thread);
        }
    }
    if (!mi_busy) { free(m); n = 0; }
    pthread_mutex_unlock(&mi_lock);
    return n;
}

uint64_t switchblade_mac_menu_items_read(uint64_t host, uint8_t *b, uint64_t cap) {
    pthread_mutex_lock(&mi_lock);
    size_t n = b && mi_result.host == host && mi_result.len <= cap ? mi_result.len : 0;
    if (n) memcpy(b, mi_result.bytes, n);
    pthread_mutex_unlock(&mi_lock);
    return n;
}

uint64_t switchblade_mac_menu_items_press(uint64_t host, uint64_t pid, const uint8_t *spec, uint64_t len) {
    if (!host || !pid || !spec || !len || len >= 2560 || memchr(spec, 0, len)) return 0;
    pthread_mutex_lock(&mi_lock);
    bool ready = !mi_busy && mi_result.host == host && mi_result.pid == pid;
    if (ready) mi_busy = true;
    pthread_mutex_unlock(&mi_lock);
    if (!ready) return 0;
    char text[2560];
    memcpy(text, spec, len); text[len] = 0;
    LinuxMenu m = { .host = host, .pid = pid, .press = text };
    linux_menu_scan(&m);
    pthread_mutex_lock(&mi_lock);
    mi_busy = false;
    pthread_mutex_unlock(&mi_lock);
    return m.pressed;
}
