// Local control socket for Linux: the ctl_start / take / reply / stop / call externs.
#define _GNU_SOURCE
#include "os_linux_internal.h"
#include "ctl_framing.h"
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>

// ============================================================================
// Local POSIX Unix Control Socket (ctl_start / take / reply / stop / call)
// ============================================================================
static pthread_mutex_t g_ctl_mu = PTHREAD_MUTEX_INITIALIZER;
static _Atomic int     g_ctl_listen = -1;
static char            g_ctl_path[512];
static _Atomic bool    g_ctl_stop_flag = false;
static uint64_t        g_ctl_host = 0;
static int             g_ctl_req_fds[16] = { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };
static uint64_t        g_ctl_req_ids[16];
static char           *g_ctl_req_body[16];
static int             g_ctl_q_head = 0, g_ctl_q_tail = 0;
static uint64_t        g_ctl_next_id = 1;

static bool linux_ctl_write_all(int fd, const char *buf, size_t len) {
    size_t off = 0;
    while (off < len) {
        ssize_t w = send(fd, buf + off, len - off, MSG_NOSIGNAL);
        if (w < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (w == 0) return false;
        off += (size_t)w;
    }
    return true;
}

static ptrdiff_t linux_ctl_recv_cb(void *ctx, char *buf, size_t len) {
    ssize_t r = recv(*(const int *)ctx, buf, len, 0);
    if (r < 0) return errno == EINTR ? -2 : -1;
    return (ptrdiff_t)r;
}

static bool linux_ctl_peer_uid_ok(int fd) {
    struct ucred cred;
    socklen_t len = (socklen_t)sizeof(cred);
    return getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cred, &len) == 0 &&
           len == (socklen_t)sizeof(cred) &&
           cred.uid == geteuid();
}

uint64_t switchblade_mac_ctl_stop(uint64_t h);

static void *ctl_accept_thread(void *arg) {
    (void)arg;
    while (!atomic_load(&g_ctl_stop_flag)) {
        int lfd = atomic_load(&g_ctl_listen);
        if (lfd < 0) break;
        int cfd = accept4(lfd, NULL, NULL, SOCK_CLOEXEC);
        if (cfd < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (!linux_ctl_peer_uid_ok(cfd)) {
            close(cfd);
            continue;
        }
        struct timeval tv = { .tv_sec = 5, .tv_usec = 0 };
        (void)setsockopt(cfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        (void)setsockopt(cfd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
        size_t n = 0;
        SbCtlReadStatus rstat = SB_CTL_READ_EOF_OR_ERR;
        char *buf = sb_ctl_read_line_alloc(linux_ctl_recv_cb, &cfd, SB_CTL_MAX_REQ, &n, &rstat);
        if (!buf) {
            if (rstat == SB_CTL_READ_TOO_LARGE) {
                (void)linux_ctl_write_all(cfd, SB_CTL_ERR_REQ_TOO_LARGE_NL, sizeof(SB_CTL_ERR_REQ_TOO_LARGE_NL) - 1u);
                (void)shutdown(cfd, SHUT_WR);
            }
            close(cfd);
            continue;
        }
        pthread_mutex_lock(&g_ctl_mu);
        int next = (g_ctl_q_tail + 1) % 16;
        if (!atomic_load(&g_ctl_stop_flag) && next != g_ctl_q_head) {
            uint64_t id = g_ctl_next_id++;
            if (g_ctl_req_fds[g_ctl_q_tail] >= 0) {
                close(g_ctl_req_fds[g_ctl_q_tail]);
                g_ctl_req_fds[g_ctl_q_tail] = -1;
            }
            if (g_ctl_req_body[g_ctl_q_tail]) {
                free(g_ctl_req_body[g_ctl_q_tail]);
                g_ctl_req_body[g_ctl_q_tail] = NULL;
            }
            g_ctl_req_fds[g_ctl_q_tail] = cfd;
            g_ctl_req_ids[g_ctl_q_tail] = id;
            g_ctl_req_body[g_ctl_q_tail] = buf;
            g_ctl_q_tail = next;
            uint64_t host = g_ctl_host;
            pthread_mutex_unlock(&g_ctl_mu);
            gui2_linux_shell_post_menu(host, GUI2_MENU_CONTROL_REQ, 0);
        } else {
            pthread_mutex_unlock(&g_ctl_mu);
            free(buf);
            close(cfd);
        }
    }
    return NULL;
}

uint64_t switchblade_mac_ctl_start(uint64_t h, const uint8_t *p, uint64_t pl) {
    if (!p || pl == 0 || pl >= sizeof(g_ctl_path)) return 0;
    if (atomic_load(&g_ctl_listen) >= 0) (void)switchblade_mac_ctl_stop(h);
    char path[sizeof(g_ctl_path)];
    os_lin_cstr_from_slice(path, sizeof(path), p, pl);
    struct sockaddr_un addr; memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    if (strlen(path) >= sizeof(addr.sun_path)) return 0;
    snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", path);
    (void)os_lin_mkdir_parent_0700(path);
    // Probe any existing socket with a non-blocking connect() so a live instance is never stolen;
    // only unlink stale socket files (ECONNREFUSED / ENOENT).
    struct stat st;
    if (lstat(path, &st) == 0) {
        if (!S_ISSOCK(st.st_mode) || st.st_uid != geteuid()) return 0;
        int pfd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
        if (pfd < 0) return 0;
        int cr = connect(pfd, (struct sockaddr *)&addr, sizeof(addr));
        int cerr = errno;
        close(pfd);
        if (cr == 0 || (cerr != ECONNREFUSED && cerr != ENOENT)) return 0;
        if (unlink(path) != 0 && errno != ENOENT) return 0;
    } else if (errno != ENOENT) {
        return 0;
    }
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return 0;
    (void)fchmod(fd, 0600);
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) { close(fd); return 0; }
    (void)chmod(path, 0600);
    if (listen(fd, 8) != 0) { close(fd); unlink(path); return 0; }
    pthread_mutex_lock(&g_ctl_mu);
    snprintf(g_ctl_path, sizeof(g_ctl_path), "%s", path);
    for (int i = 0; i < 16; i++) {
        if (g_ctl_req_fds[i] >= 0) { close(g_ctl_req_fds[i]); g_ctl_req_fds[i] = -1; }
        if (g_ctl_req_body[i]) { free(g_ctl_req_body[i]); g_ctl_req_body[i] = NULL; }
        g_ctl_req_ids[i] = 0;
    }
    g_ctl_q_head = 0;
    g_ctl_q_tail = 0;
    g_ctl_host = h;
    atomic_store(&g_ctl_stop_flag, false);
    atomic_store(&g_ctl_listen, fd);
    pthread_mutex_unlock(&g_ctl_mu);
    pthread_t th;
    if (pthread_create(&th, NULL, ctl_accept_thread, NULL) != 0) {
        (void)switchblade_mac_ctl_stop(h);
        return 0;
    }
    pthread_detach(th);
    return 1;
}

uint64_t switchblade_mac_ctl_take(uint64_t h, uint8_t *b, uint64_t c) {
    (void)h;
    if (!b || c == 0) return 0;
    pthread_mutex_lock(&g_ctl_mu);
    if (g_ctl_q_head == g_ctl_q_tail) { pthread_mutex_unlock(&g_ctl_mu); return 0; }
    int slot = g_ctl_q_head;
    uint64_t id = g_ctl_req_ids[slot];
    char *body = g_ctl_req_body[slot];
    size_t blen = body ? strlen(body) : 0u;
    char hbuf[32];
    int hdr = snprintf(hbuf, sizeof(hbuf), "%llu\t", (unsigned long long)id);
    if (hdr <= 0) { pthread_mutex_unlock(&g_ctl_mu); return 0; }
    uint64_t out_len = (uint64_t)hdr + (uint64_t)blen;
    if (out_len + 1u > c) {
        pthread_mutex_unlock(&g_ctl_mu);
        return out_len + 1u;
    }
    g_ctl_req_body[slot] = NULL;
    g_ctl_q_head = (slot + 1) % 16;
    memcpy(b, hbuf, (size_t)hdr);
    if (blen > 0u) memcpy(b + hdr, body, blen);
    b[out_len] = '\0';
    pthread_mutex_unlock(&g_ctl_mu);
    free(body);
    return out_len;
}

uint64_t switchblade_mac_ctl_reply(uint64_t h, uint64_t id, const uint8_t *r, uint64_t rl) {
    (void)h;
    pthread_mutex_lock(&g_ctl_mu);
    int fd = -1;
    for (int i = 0; i < 16; i++) {
        if (g_ctl_req_ids[i] == id && g_ctl_req_fds[i] >= 0) {
            fd = g_ctl_req_fds[i];
            g_ctl_req_fds[i] = -1;
            break;
        }
    }
    pthread_mutex_unlock(&g_ctl_mu);
    if (fd < 0) return 0;
    if (rl > SB_CTL_MAX_RESP) {
        r = (const uint8_t *)SB_CTL_ERR_RESP_TOO_LARGE;
        rl = sizeof(SB_CTL_ERR_RESP_TOO_LARGE) - 1u;
    }
    if (r && rl > 0) (void)linux_ctl_write_all(fd, (const char *)r, (size_t)rl);
    (void)linux_ctl_write_all(fd, "\n", 1);
    close(fd);
    return 1;
}

uint64_t switchblade_mac_ctl_stop(uint64_t h) {
    (void)h;
    atomic_store(&g_ctl_stop_flag, true);
    int lfd = atomic_exchange(&g_ctl_listen, -1);
    if (lfd >= 0) {
        (void)shutdown(lfd, SHUT_RDWR);
        close(lfd);
    }
    pthread_mutex_lock(&g_ctl_mu);
    if (g_ctl_path[0]) {
        unlink(g_ctl_path);
        g_ctl_path[0] = '\0';
    }
    for (int i = 0; i < 16; i++) {
        if (g_ctl_req_fds[i] >= 0) { close(g_ctl_req_fds[i]); g_ctl_req_fds[i] = -1; }
        if (g_ctl_req_body[i]) { free(g_ctl_req_body[i]); g_ctl_req_body[i] = NULL; }
        g_ctl_req_ids[i] = 0;
    }
    g_ctl_q_head = 0;
    g_ctl_q_tail = 0;
    pthread_mutex_unlock(&g_ctl_mu);
    return 1;
}

uint64_t switchblade_mac_ctl_call(const uint8_t *p, uint64_t pl, const uint8_t *r, uint64_t rl, uint8_t *o, uint64_t oc) {
    if (!p || pl == 0 || !r || !o || oc == 0) return 0;
    char path[512]; os_lin_cstr_from_slice(path, sizeof(path), p, pl);
    struct sockaddr_un addr; memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    if (strlen(path) >= sizeof(addr.sun_path)) return 0;
    snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", path);
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return 0;
    struct timeval tv = { .tv_sec = 5, .tv_usec = 0 };
    (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) { close(fd); return 0; }
    if (rl > SB_CTL_MAX_REQ) {
        close(fd);
        return sb_ctl_copy_err(o, oc, SB_CTL_ERR_REQ_TOO_LARGE, sizeof(SB_CTL_ERR_REQ_TOO_LARGE) - 1u);
    }
    if (!linux_ctl_write_all(fd, (const char *)r, (size_t)rl) || !linux_ctl_write_all(fd, "\n", 1)) {
        close(fd);
        return 0;
    }
    SbCtlReadStatus rstat = SB_CTL_READ_EOF_OR_ERR;
    size_t total = sb_ctl_read_line_into(linux_ctl_recv_cb, &fd, (char *)o, (size_t)oc, &rstat);
    close(fd);
    if (rstat == SB_CTL_READ_TOO_LARGE) {
        return sb_ctl_copy_err(o, oc, SB_CTL_ERR_RESP_TOO_LARGE, sizeof(SB_CTL_ERR_RESP_TOO_LARGE) - 1u);
    }
    return (uint64_t)total;
}
