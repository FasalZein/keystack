// Keep compositor round trips off the UI thread. Return only complete snapshots.
static pthread_mutex_t list_lock = PTHREAD_MUTEX_INITIALIZER;
static uint8_t list_snapshot[262144];
static size_t list_len;
static uint64_t list_owner, list_pending;

static void *linux_list_worker(void *arg) {
    uint64_t host = (uint64_t)(uintptr_t)arg;
    uint8_t *buf = malloc(sizeof(list_snapshot));
    size_t len = buf ? switchblade_mac_window_metrics_read(host, UINT64_MAX, buf, sizeof(list_snapshot)) : 0;
    pthread_mutex_lock(&list_lock);
    list_owner = host;
    list_len = len;
    if (len) memcpy(list_snapshot, buf, len);
    list_pending = 0;
    pthread_mutex_unlock(&list_lock);
    free(buf);
    gui2_linux_shell_post_menu(host, SWITCHBLADE_MENU_WINDOWS_READY, 0);
    return NULL;
}

uint64_t switchblade_mac_windows_request(uint64_t host) {
    if (!host || gui2_linux_shell_is_headless(host)) return 0;
    pthread_mutex_lock(&list_lock);
    if (!list_pending) {
        pthread_t worker;
        if (!pthread_create(&worker, NULL, linux_list_worker, (void *)(uintptr_t)host)) {
            list_pending = host;
            pthread_detach(worker);
        }
    }
    bool ok = list_pending == host;
    pthread_mutex_unlock(&list_lock);
    return ok;
}

uint64_t switchblade_mac_windows_read(uint64_t host, uint8_t *buf, uint64_t cap) {
    pthread_mutex_lock(&list_lock);
    size_t n = buf && list_owner == host && list_len <= cap ? list_len : 0;
    if (n) memcpy(buf, list_snapshot, n);
    pthread_mutex_unlock(&list_lock);
    return n;
}
