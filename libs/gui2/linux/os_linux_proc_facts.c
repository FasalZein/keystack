// Linux process facts for the shared process model (src/system/proc_wire.blood) and the checked
// graceful stop. Only libc: owner, start time, executable, working folder, every TCP/UDP listener
// (IPv4 and IPv6), established TCP connections, CPU from two samples, resident memory.
// Start time from /proc/<pid>/stat field 22 plus btime, and the rule "signal only while the start
// time still matches", follow Anomaly's bpm.procs (blood/apps/bpm/procs/linux.blood, sys.blood;
// MIT, Copyright (c) 2026 Anomaly). Unreadable fields are written as "?" (unknown), never as 0.
#define _GNU_SOURCE
#include "../../switchblade_host/proc_facts_wire.h"
#include <dirent.h>
#include <errno.h>
#include <pwd.h>
#include <pthread.h>
#include <signal.h>
#include <stdbool.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

typedef struct { uint64_t ino; char kind; char addr[48]; unsigned port; bool listen; bool est; } PfSock;
typedef struct { int pid; unsigned long long start_ticks, ticks; } PfPrev;

// Root can collect on a worker during a Ports refresh. Keep OS reads outside the lock.
static pthread_mutex_t pf_history = PTHREAD_MUTEX_INITIALIZER;
static PfPrev *pf_prev; static size_t pf_nprev; static double pf_prev_t;

// The kernel changes btime on a clock step. Freeze the first successful reading
// across all scan threads so only field 22 varies in the epoch-us wire identity.
static long long pf_time_origin(void) {
    static atomic_llong origin = -1;
    long long cached = atomic_load(&origin);
    if (cached >= 0) return cached;
    FILE *f = fopen("/proc/stat", "re");
    if (!f) return -1;
    char line[512]; long long bt = -1;
    while (fgets(line, sizeof line, f)) if (sscanf(line, "btime %lld", &bt) == 1) break;
    fclose(f);
    if (bt >= 0) atomic_compare_exchange_strong(&origin, &cached, bt);
    return atomic_load(&origin);
}

// Fields after the ")" that ends comm: state ppid ... utime(14) stime(15) ... starttime(22) ... rss(24).
static bool pf_stat(int pid, char *name, size_t nsz, int *ppid, unsigned long long *ticks,
                    unsigned long long *start_ticks, long long *rss_pages) {
    char path[64], buf[2048];
    snprintf(path, sizeof path, "/proc/%d/stat", pid);
    FILE *f = fopen(path, "re");
    if (!f) return false;
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;
    char *l = strchr(buf, '('), *r = strrchr(buf, ')');
    if (!l || !r || r < l) return false;
    size_t cl = (size_t)(r - l - 1);
    if (name) { if (cl >= nsz) cl = nsz - 1; memcpy(name, l + 1, cl); name[cl] = 0; }
    char st; unsigned long long ut, stt, sta; long long rss; int pp;
    if (sscanf(r + 2, "%c %d %*d %*d %*d %*d %*u %*u %*u %*u %*u %llu %llu %*d %*d %*d %*d %*d %*d %llu %*u %lld",
               &st, &pp, &ut, &stt, &sta, &rss) != 6) return false;
    if (ppid) *ppid = pp;
    if (ticks) *ticks = ut + stt;
    if (start_ticks) *start_ticks = sta;
    if (rss_pages) *rss_pages = rss;
    return true;
}

// A one-to-one encoding of raw ticks at Linux USER_HZ, preserving the existing
// display and wire format for the list, review, checked stop and later refresh.
static long long pf_encode_start(unsigned long long sta, long long btime, long hz) {
    if (btime < 0 || hz <= 0 || hz > 1000000) return -1;
    return btime * 1000000LL + (long long)(sta / (unsigned long long)hz) * 1000000LL
        + (long long)((sta % (unsigned long long)hz) * 1000000ULL / (unsigned long long)hz);
}

static long long pf_start_us(int pid) {
    unsigned long long sta;
    if (!pf_stat(pid, NULL, 0, NULL, NULL, &sta, NULL)) return -1;
    return pf_encode_start(sta, pf_time_origin(), sysconf(_SC_CLK_TCK));
}

static long pf_euid(int pid) {
    char path[64], line[256];
    snprintf(path, sizeof path, "/proc/%d/status", pid);
    FILE *f = fopen(path, "re");
    if (!f) return -1;
    long euid = -1; unsigned long a, b;
    while (fgets(line, sizeof line, f)) if (sscanf(line, "Uid:\t%lu\t%lu", &a, &b) == 2) { euid = (long)b; break; }
    fclose(f);
    return euid;
}

static void pf_addr(const char *hex, bool v6, char *out, size_t osz) {
    unsigned char b[16] = {0};
    size_t nb = v6 ? 16 : 4;
    for (size_t i = 0; i < nb; i++) { unsigned v = 0; sscanf(hex + i * 2, "%2x", &v); b[i] = (unsigned char)v; }
    if (!v6) { snprintf(out, osz, "%u.%u.%u.%u", b[3], b[2], b[1], b[0]); return; }
    // /proc stores IPv6 as four host-order 32-bit words.
    unsigned char a[16];
    for (int w = 0; w < 4; w++) for (int k = 0; k < 4; k++) a[w * 4 + k] = b[w * 4 + 3 - k];
    bool zero = true; for (int i = 0; i < 16; i++) if (a[i]) zero = false;
    if (zero) { snprintf(out, osz, "::"); return; }
    bool lo = true; for (int i = 0; i < 15; i++) if (a[i]) lo = false;
    if (lo && a[15] == 1) { snprintf(out, osz, "::1"); return; }
    size_t o = 0;
    for (int i = 0; i < 16 && o + 6 < osz; i += 2) o += (size_t)snprintf(out + o, osz - o, "%s%x", i ? ":" : "", (a[i] << 8) | a[i + 1]);
}

static size_t pf_net(const char *file, char kind, bool v6, bool udp, PfSock *s, size_t n, size_t cap, bool *ok) {
    FILE *f = fopen(file, "re");
    if (!f) { if (errno != ENOENT) *ok = false; return n; }
    char line[512];
    if (!fgets(line, sizeof line, f)) { *ok = false; fclose(f); return n; }
    while (n < cap && fgets(line, sizeof line, f)) {
        char la[64], ra[64]; unsigned lp, rp, st; unsigned long long ino;
        if (sscanf(line, " %*d: %63[0-9A-Fa-f]:%x %63[0-9A-Fa-f]:%x %x %*s %*s %*s %*d %*d %llu",
                   la, &lp, ra, &rp, &st, &ino) != 6 || ino == 0) continue;
        PfSock *x = &s[n];
        x->ino = ino; x->kind = kind; x->port = lp;
        x->listen = udp ? (st == 7 && rp == 0) : st == 0x0A;
        x->est = !udp && st == 0x01;
        if (!x->listen && !x->est) continue;
        pf_addr(la, v6, x->addr, sizeof x->addr);
        n++;
    }
    if (ferror(f) || n == cap) *ok = false;  // A partial table cannot establish zero listeners.
    fclose(f);
    return n;
}

static int pf_cmp_ino(const void *a, const void *b) {
    uint64_t x = ((const PfSock *)a)->ino, y = ((const PfSock *)b)->ino;
    return x < y ? -1 : x > y;
}

static double pf_now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + (double)t.tv_nsec / 1e9; }

#define PF_SOCK_CAP 65536
#define PF_PROC_CAP 8192

static size_t pf_sockets(PfSock *socks, bool *ok) {
    bool net_ok = true; size_t ns = 0;
    ns = pf_net("/proc/net/tcp", '4', false, false, socks, ns, PF_SOCK_CAP, &net_ok);
    ns = pf_net("/proc/net/tcp6", '6', true, false, socks, ns, PF_SOCK_CAP, &net_ok);
    ns = pf_net("/proc/net/udp", 'u', false, true, socks, ns, PF_SOCK_CAP, &net_ok);
    ns = pf_net("/proc/net/udp6", 'v', true, true, socks, ns, PF_SOCK_CAP, &net_ok);
    qsort(socks, ns, sizeof *socks, pf_cmp_ino);
    *ok = net_ok;
    return ns;
}

static void pf_descriptors(PfFacts *f, long pid, PfSock *socks, size_t ns, bool net_ok) {
    char p[64];
    snprintf(p, sizeof p, "/proc/%ld/fd", pid);
    DIR *fd = net_ok ? opendir(p) : NULL;
    if (fd) {
        f->listeners_known = true; f->conns = 0;
        struct dirent *fe;
        for (;;) {
            errno = 0;
            fe = readdir(fd);
            if (!fe) { if (errno) f->listeners_known = false; break; }
            char lp[96], ln[64];
            if (fe->d_name[0] == '.') continue;
            snprintf(lp, sizeof lp, "%s/%s", p, fe->d_name);
            ssize_t k = readlink(lp, ln, sizeof ln - 1);
            if (k <= 0) { f->listeners_known = false; continue; }
            ln[k] = 0;
            unsigned long long ino;
            if (sscanf(ln, "socket:[%llu]", &ino) != 1) continue;
            PfSock key = { .ino = ino };
            PfSock *hit = bsearch(&key, socks, ns, sizeof *socks, pf_cmp_ino);
            if (!hit) continue;
            if (hit->est) f->conns++;
            else pf_facts_listener(f, hit->kind, hit->addr, hit->port);
        }
        closedir(fd);
    }
}

uint64_t switchblade_mac_proc_facts(uint8_t *buf, uint64_t cap) {
    if (!buf || cap < 64) return 0;
    long long btime = pf_time_origin();
    DIR *d = opendir("/proc");
    if (!d || btime < 0) { if (d) closedir(d); return 0; }
    PfSock *socks = malloc(PF_SOCK_CAP * sizeof *socks);
    PfPrev *now = malloc(PF_PROC_CAP * sizeof *now);
    if (!socks || !now) { free(socks); free(now); closedir(d); return 0; }
    bool net_ok;
    size_t ns = pf_sockets(socks, &net_ok);
    double t = pf_now();
    long hz = sysconf(_SC_CLK_TCK); long page = sysconf(_SC_PAGESIZE);
    PfWire w = { buf, cap, 0, true };
    pf_wire_header(&w, (int)getpid(), (unsigned)geteuid());
    size_t nnow = 0; struct dirent *e;
    while ((e = readdir(d))) {
        char *endp; long pid = strtol(e->d_name, &endp, 10);
        if (*endp || pid <= 0) continue;
        char name[256]; int ppid; unsigned long long ticks, sta; long long rss;
        if (!pf_stat((int)pid, name, sizeof name, &ppid, &ticks, &sta, &rss)) continue;  // exited meanwhile
        PfFacts f; pf_facts_init(&f);
        f.pid = (int)pid; f.ppid = ppid; f.name = name;
        long euid = pf_euid((int)pid);
        f.uid = euid; struct passwd pw, *pr = NULL; char pwb[1024];
        if (euid >= 0 && getpwuid_r((uid_t)euid, &pw, pwb, sizeof pwb, &pr) == 0 && pr) f.owner = pr->pw_name;
        f.start_us = pf_encode_start(sta, btime, hz);
        if (page > 0) f.rss = rss * page;
        pthread_mutex_lock(&pf_history);
        double dt = pf_prev ? t - pf_prev_t : 0;
        if (pf_prev && dt > 0 && hz > 0)
            for (size_t k = 0; k < pf_nprev; k++)
                if (pf_prev[k].pid == pid && pf_prev[k].start_ticks == sta && ticks >= pf_prev[k].ticks) {
                    f.cpu_x10 = (long long)(((double)(ticks - pf_prev[k].ticks) / (double)hz) / dt * 1000.0 + 0.5);
                    break;
                }
        pthread_mutex_unlock(&pf_history);
        if (nnow < PF_PROC_CAP) now[nnow++] = (PfPrev){ (int)pid, sta, ticks };
        char p[64], exe[4096], cwd[4096];
        snprintf(p, sizeof p, "/proc/%ld/exe", pid);
        ssize_t l = readlink(p, exe, sizeof exe - 1); if (l > 0 && (size_t)l < sizeof exe - 1) { exe[l] = 0; f.exe = exe; }
        snprintf(p, sizeof p, "/proc/%ld/cwd", pid);
        l = readlink(p, cwd, sizeof cwd - 1); if (l > 0) { cwd[l] = 0; f.cwd = cwd; }
        f.system = euid >= 0 && euid < 1000 && (long)geteuid() != euid ? 1 : (euid >= 0 ? 0 : -1);
        if (sta == 0 || ppid == 2 || pid == 2) f.system = 1;  // kernel threads
        pf_descriptors(&f, pid, socks, ns, net_ok);
        pf_wire_row(&w, &f);
    }
    closedir(d);
    free(socks);
    pthread_mutex_lock(&pf_history);
    if (now && t > pf_prev_t) {
        PfPrev *old = pf_prev;
        pf_prev = now; pf_nprev = nnow; pf_prev_t = t;
        now = old;
    }
    pthread_mutex_unlock(&pf_history);
    free(now);
    return w.ok ? w.len : 0;
}

// Sends the graceful request (SIGTERM) or, with force for the launcher's Force Quit, SIGKILL to
// the process `pid` that started at `start_us`, only when it is still that process and belongs
// to this user. pidfd pins the process: a pid reused after pidfd_open fails with ESRCH.
static uint64_t pf_signal(uint64_t pid, int64_t start_us, uint64_t force, const PfReview *review) {
    if (pid <= 1 || pid > 0x7fffffff || (pid_t)pid == getpid() || (pid_t)pid == getppid()) return PF_STOP_REFUSED;
#if defined(SYS_pidfd_open) && defined(SYS_pidfd_send_signal)
    int sig = force ? SIGKILL : SIGTERM;
    // Never fall back to kill(pid): the number could be recycled after the read.
    int pfd = (int)syscall(SYS_pidfd_open, (pid_t)pid, 0);
    if (pfd < 0) return errno == ESRCH ? PF_STOP_GONE : PF_STOP_DENIED;
    uint64_t rc = 0;
    if (review) {
        PfSock *socks = malloc(PF_SOCK_CAP * sizeof *socks);
        if (!socks) { close(pfd); return PF_STOP_NETWORK_UNKNOWN; }
        bool ok;
        size_t ns = pf_sockets(socks, &ok);
        PfFacts f; pf_facts_init(&f);
        pf_descriptors(&f, (long)pid, socks, ns, ok);
        free(socks);
        char file[64], exe[4096];
        snprintf(file, sizeof file, "/proc/%ld/exe", (long)pid);
        ssize_t n = readlink(file, exe, sizeof exe - 1);
        if (n > 0 && (size_t)n < sizeof exe - 1) { exe[n] = 0; f.exe = exe; }
        f.uid = pf_euid((int)pid);
        rc = pf_check_review(review, &f);
    }
    long long st = pf_start_us((int)pid);
    long euid = pf_euid((int)pid);
    if (st < 0) rc = review ? PF_STOP_DENIED : PF_STOP_GONE;
    else if (st != start_us) rc = PF_STOP_REUSED;
    else if (euid != (long)geteuid()) rc = PF_STOP_NOT_OWNER;
    else if (!rc) rc = syscall(SYS_pidfd_send_signal, pfd, sig, NULL, 0) == 0 ? PF_STOP_SENT : (errno == ESRCH ? PF_STOP_GONE : PF_STOP_DENIED);
    close(pfd);
    return rc;
#else
    (void)start_us; (void)force; (void)review;
    return PF_STOP_DENIED;
#endif
}

// Start identity of one pid for the launcher list, or -1 when unknown.
uint64_t switchblade_mac_proc_signal_checked(uint64_t pid, int64_t start_us, uint64_t force) {
    return pf_signal(pid, start_us, force, NULL);
}

uint64_t switchblade_mac_proc_stop_reviewed(uint64_t pid, int64_t start_us, uint64_t uid, uint64_t conns,
    const uint8_t *exe, uint64_t exe_len, const uint8_t *listeners, uint64_t listeners_len) {
    const PfReview r = { uid, conns, exe, listeners, exe_len, listeners_len };
    return pf_signal(pid, start_us, 0, &r);
}

int64_t switchblade_mac_proc_start_us(uint64_t pid) {
    if (pid == 0 || pid > 0x7fffffff) return -1;
    return pf_start_us((int)pid);
}
