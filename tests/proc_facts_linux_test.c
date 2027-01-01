// Real run of the Linux process backend (libs/gui2/linux/os_linux_proc_facts.c) against a
// listener this test forks itself. Signals reach only that child.
//   cc -std=c2x -Wall -Wextra -Werror -D_GNU_SOURCE tests/proc_facts_linux_test.c \
//      libs/gui2/linux/os_linux_proc_facts.c -o /tmp/pf && /tmp/pf
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <assert.h>
#include <pthread.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#include "../libs/switchblade_host/proc_facts_wire.h"

uint64_t switchblade_mac_proc_facts(uint8_t *buf, uint64_t cap);
uint64_t switchblade_mac_proc_stop_reviewed(uint64_t pid, int64_t start_us, uint64_t uid, uint64_t conns,
    const uint8_t *exe, uint64_t exe_len, const uint8_t *listeners, uint64_t listeners_len);
uint64_t switchblade_mac_proc_signal_checked(uint64_t pid, int64_t start_us, uint64_t force);
int64_t switchblade_mac_proc_start_us(uint64_t pid);

static int listen_any(int family) {
    int s = socket(family, SOCK_STREAM, 0);
    if (family == AF_INET) {
        struct sockaddr_in a = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
        if (bind(s, (struct sockaddr *)&a, sizeof a) || listen(s, 4)) return -1;
    } else {
        struct sockaddr_in6 a = { .sin6_family = AF_INET6, .sin6_addr = in6addr_loopback };
        if (bind(s, (struct sockaddr *)&a, sizeof a) || listen(s, 4)) return -1;
    }
    return s;
}

static unsigned port_of(int s) {
    struct sockaddr_storage a; socklen_t n = sizeof a;
    getsockname(s, (struct sockaddr *)&a, &n);
    return a.ss_family == AF_INET ? ntohs(((struct sockaddr_in *)&a)->sin_port) : ntohs(((struct sockaddr_in6 *)&a)->sin6_port);
}

// Forks a child that listens on IPv4 (and IPv6 once it reads a byte on `grow`); returns its pid.
static pid_t start_listener(unsigned *port, int *grow_w) {
    int ready[2], grow[2];
    assert(pipe(ready) == 0 && pipe(grow) == 0);
    pid_t pid = fork();
    if (pid == 0) {
        alarm(20);
        close(ready[0]); close(grow[1]);
        // Probe with an impossible start: safe even on a backend missing the parent guard.
        for (unsigned force = 0; force <= 1; force++)
            assert(switchblade_mac_proc_signal_checked(getppid(), -1, force) == PF_STOP_REFUSED);
        int s = listen_any(AF_INET);
        unsigned p = port_of(s);
        assert(write(ready[1], &p, sizeof p) == sizeof p);
        char b;
        if (read(grow[0], &b, 1) == 1) { int s6 = listen_any(AF_INET6); (void)s6; assert(write(ready[1], &p, sizeof p) == sizeof p); }
        for (;;) pause();
    }
    assert(pid > 1);
    close(ready[1]); close(grow[0]);
    assert(read(ready[0], port, sizeof *port) == sizeof *port);
    *grow_w = grow[1];
    // keep ready[0] open for the grow acknowledgement
    *grow_w |= ready[0] << 16;
    return pid;
}

static char g_buf[8 << 20];

// The launcher worker can overlap a refresh in Ports. Each call owns its output.
static void *read_concurrently(void *unused) {
    (void)unused;
    uint8_t *buf = malloc(sizeof g_buf);
    assert(buf);
    for (int i = 0; i < 3; ++i) {
        uint64_t n = switchblade_mac_proc_facts(buf, sizeof g_buf);
        assert(n >= 6 && !memcmp(buf, "facts\t", 6));
    }
    free(buf);
    return 0;
}

// The child's row, copied into `row`; false when absent.
static bool row_of(pid_t pid, char *row, size_t cap) {
    uint64_t n = switchblade_mac_proc_facts((uint8_t *)g_buf, sizeof g_buf - 1);
    assert(n > 0);  // a failed scan is a failure
    g_buf[n] = 0;
    assert(strncmp(g_buf, "facts\t", 6) == 0);
    char key[32]; int kl = snprintf(key, sizeof key, "\n%d\t", (int)pid);
    char *at = strstr(g_buf, key);
    if (!at) return false;
    at++;
    char *end = strchr(at, '\n');
    size_t len = end ? (size_t)(end - at) : strlen(at);
    if (len >= cap) len = cap - 1;
    memcpy(row, at, len); row[len] = 0;
    (void)kl;
    return true;
}

// Field `i` (0-based, tab-separated) of `row`.
static void field(const char *row, int i, char *out, size_t cap) {
    const char *p = row;
    for (int k = 0; k < i; k++) { p = strchr(p, '\t'); assert(p); p++; }
    size_t l = strcspn(p, "\t");
    if (l >= cap) l = cap - 1;
    memcpy(out, p, l); out[l] = 0;
}

int main(void) {
    pthread_t worker;
    assert(!pthread_create(&worker, NULL, read_concurrently, NULL));
    read_concurrently(NULL);
    assert(!pthread_join(worker, NULL));
    unsigned port = 0; int pipes = 0;
    pid_t child = start_listener(&port, &pipes);
    int grow_w = pipes & 0xffff, ack_r = pipes >> 16;
    char row[4096], f[2048], want[64];
    assert(row_of(child, row, sizeof row));
    field(row, 2, f, sizeof f); assert((unsigned)atoi(f) == geteuid());          // owner uid
    field(row, 3, f, sizeof f); assert(strcmp(f, "?") != 0);                     // owner name known
    field(row, 4, f, sizeof f); long long start = atoll(f); assert(start > 0);   // start identity
    assert(start == switchblade_mac_proc_start_us((uint64_t)child));
    field(row, 9, f, sizeof f); assert(f[0] == '/');                             // executable
    field(row, 7, f, sizeof f); assert(strcmp(f, "0") == 0);                     // no connections
    field(row, 12, f, sizeof f);
    snprintf(want, sizeof want, "4|127.0.0.1|%u", port);
    assert(strcmp(f, want) == 0);                                                // its one listener
    printf("found pid %d: listener %s, uid %u, start %lld\n", (int)child, f, geteuid(), start);

    // A change after review: the child opens an IPv6 listener; the reading now differs.
    char b = 1; unsigned ack;
    assert(write(grow_w, &b, 1) == 1 && read(ack_r, &ack, sizeof ack) == sizeof ack);
    assert(row_of(child, row, sizeof row));
    field(row, 12, f, sizeof f);
    assert(strstr(f, want) && strstr(f, "6|::1|"));
    printf("changed listeners: %s\n", f);

    char path[2048], owner[32];
    field(row, 9, path, sizeof path);
    field(row, 2, owner, sizeof owner);
    uint64_t uid = strtoull(owner, NULL, 10);
    assert(switchblade_mac_proc_stop_reviewed(child, start, uid, 0,
        (const uint8_t *)path, strlen(path), (const uint8_t *)want, strlen(want)) == PF_STOP_LISTENERS);

    // A reused pid (any other start time) is refused by the backend and sends nothing.
    assert(switchblade_mac_proc_signal_checked((uint64_t)child, start + 1, 0) == PF_STOP_REUSED);
    assert(switchblade_mac_proc_signal_checked((uint64_t)child, start + 1, 1) == PF_STOP_REUSED);
    assert(waitpid(child, NULL, WNOHANG) == 0);
    // Keystack itself and pid 1 are refused.
    assert(switchblade_mac_proc_signal_checked((uint64_t)getpid(), 0, 0) == PF_STOP_REFUSED);
    assert(switchblade_mac_proc_signal_checked(1, 0, 0) == PF_STOP_REFUSED);

    // The confirmed identity: one SIGTERM through pidfd, and the child ends by it.
    assert(switchblade_mac_proc_stop_reviewed(child, start, uid, 0,
        (const uint8_t *)path, strlen(path), (const uint8_t *)f, strlen(f)) == PF_STOP_SENT);
    int status = 0;
    assert(waitpid(child, &status, 0) == child && WIFSIGNALED(status) && WTERMSIG(status) == SIGTERM);
    assert(switchblade_mac_proc_signal_checked((uint64_t)child, start, 0) == PF_STOP_GONE);
    printf("stopped by SIGTERM after confirmation; gone afterwards\nOK\n");
    return 0;
}
