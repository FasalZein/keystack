// Switchblade Studio: native libproc observation of local processes and their TCP listeners.
// No shell, no network traffic, no argv or environment. Stop policy lives in studio_process_stop.m.
#if !__has_feature(objc_arc)
#error "libs/switchblade_host/mac requires -fobjc-arc"
#endif
#import <Cocoa/Cocoa.h>
#include <arpa/inet.h>
#include <errno.h>
#include <libproc.h>
#include <limits.h>
#include <mach/mach_time.h>
#include <pwd.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/proc_info.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>
#include "studio_process_internal.h"

NSErrorDomain const SBStudioProcessErrorDomain = @"SBStudioProcessErrorDomain";

// ---------------------------------------------------------------------------------------------
// Live operations
// ---------------------------------------------------------------------------------------------

static int live_list_pids(void *ctx, pid_t *buf, int cap) {
    (void)ctx;
    if (!buf) return proc_listallpids(NULL, 0); // size estimate
    if (cap <= 0 || (size_t)cap > (size_t)INT_MAX / sizeof(pid_t)) return -1;
    int n = proc_listallpids(buf, cap * (int)sizeof(pid_t));
    if (n < 0) return -1;
    return n > cap ? cap : n;
}

static bool live_task_info(void *ctx, pid_t pid, struct proc_taskallinfo *out) {
    (void)ctx;
    return proc_pidinfo(pid, PROC_PIDTASKALLINFO, 0, out, (int)sizeof(*out)) == (int)sizeof(*out);
}

static bool live_short_info(void *ctx, pid_t pid, struct proc_bsdshortinfo *out) {
    (void)ctx;
    return proc_pidinfo(pid, PROC_PIDT_SHORTBSDINFO, 0, out, (int)sizeof(*out)) == (int)sizeof(*out);
}

static bool live_exe_path(void *ctx, pid_t pid, char *buf, size_t cap) {
    (void)ctx;
    if (cap < PROC_PIDPATHINFO_MAXSIZE) return false;
    int n = proc_pidpath(pid, buf, (uint32_t)cap);
    if (n <= 0 || (size_t)n >= cap) return false;
    buf[n] = 0;
    return buf[0] == '/';
}

static bool live_cwd_path(void *ctx, pid_t pid, char *buf, size_t cap) {
    (void)ctx;
    struct proc_vnodepathinfo vpi;
    if (proc_pidinfo(pid, PROC_PIDVNODEPATHINFO, 0, &vpi, (int)sizeof(vpi)) != (int)sizeof(vpi)) return false;
    vpi.pvi_cdir.vip_path[sizeof(vpi.pvi_cdir.vip_path) - 1] = 0;
    size_t n = strlen(vpi.pvi_cdir.vip_path);
    if (n == 0 || n >= cap || vpi.pvi_cdir.vip_path[0] != '/') return false;
    memcpy(buf, vpi.pvi_cdir.vip_path, n + 1);
    return true;
}

static int live_list_fds(void *ctx, pid_t pid, struct proc_fdinfo *buf, int cap) {
    (void)ctx;
    if (cap <= 0 || (size_t)cap > (size_t)INT_MAX / sizeof(*buf)) return -1;
    int bytes = proc_pidinfo(pid, PROC_PIDLISTFDS, 0, buf, cap * (int)sizeof(*buf));
    if (bytes <= 0) return -1; // libproc reports failure as 0; fail closed
    return bytes / (int)sizeof(*buf);
}

static int live_socket_info(void *ctx, pid_t pid, int fd, struct socket_fdinfo *out) {
    (void)ctx;
    errno = 0;
    int n = proc_pidfdinfo(pid, fd, PROC_PIDFDSOCKETINFO, out, (int)sizeof(*out));
    if (n == (int)sizeof(*out)) return 1;
    return errno == EBADF ? 0 : -1;
}

static bool live_user_name(void *ctx, uid_t uid, char *buf, size_t cap) {
    (void)ctx;
    struct passwd pw;
    struct passwd *res = NULL;
    char scratch[2048];
    if (getpwuid_r(uid, &pw, scratch, sizeof(scratch), &res) != 0 || !res || !res->pw_name) return false;
    size_t n = strlen(res->pw_name);
    if (n == 0 || n >= cap) return false;
    memcpy(buf, res->pw_name, n + 1);
    return true;
}

static bool live_home_dir(void *ctx, char *buf, size_t cap) {
    (void)ctx;
    struct passwd pw;
    struct passwd *res = NULL;
    char scratch[2048];
    if (getpwuid_r(getuid(), &pw, scratch, sizeof(scratch), &res) != 0 || !res || !res->pw_dir) return false;
    size_t n = strlen(res->pw_dir);
    if (n == 0 || n >= cap) return false;
    memcpy(buf, res->pw_dir, n + 1);
    return true;
}

static bool live_file_exists(void *ctx, const char *path) {
    (void)ctx;
    struct stat st;
    return lstat(path, &st) == 0;
}

static int64_t live_wall_us(void *ctx) {
    (void)ctx;
    struct timeval tv;
    if (gettimeofday(&tv, NULL) != 0) return 0;
    return (int64_t)tv.tv_sec * 1000000 + (int64_t)tv.tv_usec;
}

static uint64_t live_mono_ns(void *ctx) {
    (void)ctx;
    return clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
}

static uint64_t live_ticks_to_ns(void *ctx, uint64_t ticks) {
    (void)ctx;
    static mach_timebase_info_data_t tb;
    if (tb.denom == 0) mach_timebase_info(&tb);
    if (tb.denom == 0) return ticks;
    return (ticks / tb.denom) * tb.numer + ((ticks % tb.denom) * tb.numer) / tb.denom;
}

static int live_send_signal(void *ctx, pid_t pid, int sig) {
    (void)ctx;
    if (sig != SIGTERM) return EINVAL; // graceful only, by construction
    return kill(pid, sig) == 0 ? 0 : errno;
}

SBStudioProcOps SBStudioLiveOps(void) {
    return (SBStudioProcOps){
        .ctx = NULL,
        .self_uid = getuid(),
        .self_pid = getpid(),
        .list_pids = live_list_pids,
        .task_info = live_task_info,
        .short_info = live_short_info,
        .exe_path = live_exe_path,
        .cwd_path = live_cwd_path,
        .list_fds = live_list_fds,
        .socket_info = live_socket_info,
        .user_name = live_user_name,
        .home_dir = live_home_dir,
        .file_exists = live_file_exists,
        .wall_us = live_wall_us,
        .mono_ns = live_mono_ns,
        .cpu_ticks_to_ns = live_ticks_to_ns,
        .send_signal = live_send_signal,
    };
}

// ---------------------------------------------------------------------------------------------
// Observation
// ---------------------------------------------------------------------------------------------

static void copy_name(char *dst, size_t cap, const char *a, size_t a_cap, const char *b, size_t b_cap) {
    const char *src = a;
    size_t src_cap = a_cap;
    if (!a[0]) { src = b; src_cap = b_cap; }
    size_t n = strnlen(src, src_cap);
    if (n >= cap) n = cap - 1;
    memcpy(dst, src, n);
    dst[n] = 0;
}

static void add_port(SBStudioObservation *o, uint16_t port) {
    int i = 0;
    while (i < o->port_count && o->ports[i] < port) i++;
    if (i < o->port_count && o->ports[i] == port) return;
    if (o->port_count >= SB_STUDIO_MAX_PORTS) { o->complete = false; return; }
    memmove(&o->ports[i + 1], &o->ports[i], (size_t)(o->port_count - i) * sizeof(o->ports[0]));
    o->ports[i] = port;
    o->port_count++;
}

// Reads every descriptor; any unreadable socket or a possibly truncated list leaves it incomplete.
static void observe_sockets(const SBStudioProcOps *ops, SBStudioObservation *o) {
    o->complete = false;
    o->port_count = 0;
    o->connections = 0;
    int cap = 256;
    struct proc_fdinfo *fds = NULL;
    int count = -1;
    while (cap <= 65536) {
        fds = (struct proc_fdinfo *)calloc((size_t)cap, sizeof(*fds));
        if (!fds) return;
        count = ops->list_fds(ops->ctx, o->pid, fds, cap);
        if (count < 0) { free(fds); return; }
        if (count < cap) break;
        free(fds);
        fds = NULL;
        cap *= 4;
    }
    if (!fds) return;
    o->complete = true;
    for (int i = 0; i < count && o->complete; i++) {
        if (fds[i].proc_fdtype != PROX_FDTYPE_SOCKET) continue;
        struct socket_fdinfo si;
        memset(&si, 0, sizeof(si));
        int r = ops->socket_info(ops->ctx, o->pid, fds[i].proc_fd, &si);
        if (r == 0) continue;
        if (r < 0) { o->complete = false; break; }
        if (si.psi.soi_kind != SOCKINFO_TCP) continue;
        int state = si.psi.soi_proto.pri_tcp.tcpsi_state;
        if (state == TSI_S_LISTEN) {
            uint16_t port = ntohs((uint16_t)si.psi.soi_proto.pri_tcp.tcpsi_ini.insi_lport);
            if (port > 0) add_port(o, port);
        } else if (state == TSI_S_ESTABLISHED) {
            o->connections++;
        }
    }
    free(fds);
    if (!o->complete) { o->port_count = 0; o->connections = 0; }
}

bool SBStudioObserve(const SBStudioProcOps *ops, pid_t pid, SBStudioObservation *out) {
    memset(out, 0, sizeof(*out));
    out->pid = pid;
    if (pid <= 0) return false;
    struct proc_taskallinfo tai;
    memset(&tai, 0, sizeof(tai));
    if (ops->task_info(ops->ctx, pid, &tai)) {
        out->full = true;
        out->uid = tai.pbsd.pbi_uid;
        out->zombie = tai.pbsd.pbi_status == SZOMB;
        out->system_flag = (tai.pbsd.pbi_flags & PROC_FLAG_SYSTEM) != 0;
        out->start_us = (int64_t)tai.pbsd.pbi_start_tvsec * 1000000 + (int64_t)tai.pbsd.pbi_start_tvusec;
        out->rss = tai.ptinfo.pti_resident_size;
        out->cpu_ns = ops->cpu_ticks_to_ns(ops->ctx, tai.ptinfo.pti_total_user + tai.ptinfo.pti_total_system);
        copy_name(out->name, sizeof(out->name), tai.pbsd.pbi_name, sizeof(tai.pbsd.pbi_name),
                  tai.pbsd.pbi_comm, sizeof(tai.pbsd.pbi_comm));
    } else {
        struct proc_bsdshortinfo sbi;
        memset(&sbi, 0, sizeof(sbi));
        if (!ops->short_info(ops->ctx, pid, &sbi)) return false;
        out->uid = sbi.pbsi_uid;
        out->zombie = sbi.pbsi_status == SZOMB;
        out->system_flag = (sbi.pbsi_flags & PROC_FLAG_SYSTEM) != 0;
        copy_name(out->name, sizeof(out->name), sbi.pbsi_comm, sizeof(sbi.pbsi_comm), "", 1);
    }
    out->have_path = ops->exe_path(ops->ctx, pid, out->path, sizeof(out->path));
    if (!out->have_path) out->path[0] = 0;
    if (out->have_path) {
        const char *slash = strrchr(out->path, '/');
        if (slash && slash[1] && !out->name[0]) copy_name(out->name, sizeof(out->name), slash + 1, strlen(slash + 1) + 1, "", 1);
    }
    if (out->full && !out->zombie) observe_sockets(ops, out);
    return true;
}

// ---------------------------------------------------------------------------------------------
// Dictionaries
// ---------------------------------------------------------------------------------------------

static NSString *ns_utf8(const char *s) {
    if (!s || !s[0]) return nil;
    return [NSString stringWithUTF8String:s];
}

// Nearest enclosing directory with a project marker, below the home directory, from the cwd.
static NSString *project_name(const SBStudioProcOps *ops, pid_t pid) {
    static const char *const markers[] = {
        ".git", "package.json", "package.blood", "Cargo.toml", "go.mod", "pyproject.toml",
        "Gemfile", "deno.json", "mix.exs", "composer.json",
    };
    char dir[PATH_MAX];
    char home[PATH_MAX];
    if (!ops->cwd_path(ops->ctx, pid, dir, sizeof(dir))) return nil;
    if (!ops->home_dir(ops->ctx, home, sizeof(home))) return nil;
    size_t hl = strlen(home);
    while (hl > 1 && home[hl - 1] == '/') home[--hl] = 0;
    for (int depth = 0; depth < 8; depth++) {
        size_t dl = strlen(dir);
        while (dl > 1 && dir[dl - 1] == '/') dir[--dl] = 0;
        bool below_home = dl > hl + 1 && strncmp(dir, home, hl) == 0 && dir[hl] == '/';
        if (!below_home) return nil;
        for (size_t m = 0; m < sizeof(markers) / sizeof(markers[0]); m++) {
            char probe[PATH_MAX];
            int n = snprintf(probe, sizeof(probe), "%s/%s", dir, markers[m]);
            if (n <= 0 || (size_t)n >= sizeof(probe)) return nil;
            if (ops->file_exists(ops->ctx, probe)) return ns_utf8(strrchr(dir, '/') + 1);
        }
        char *slash = strrchr(dir, '/');
        if (!slash || slash == dir) return nil;
        *slash = 0;
    }
    return nil;
}

static NSDictionary<NSString *, id> *observation_dictionary(const SBStudioProcOps *ops, const SBStudioObservation *o,
                                                            double cpu_pct, bool have_cpu) {
    NSMutableDictionary<NSString *, id> *d = [NSMutableDictionary dictionaryWithCapacity:18];
    d[@"pid"] = @(o->pid);
    d[@"uid"] = @(o->uid);
    NSString *name = ns_utf8(o->name);
    if (name) d[@"name"] = name;
    char owner[256];
    if (ops->user_name(ops->ctx, o->uid, owner, sizeof(owner))) {
        NSString *s = ns_utf8(owner);
        if (s) d[@"owner"] = s;
    }
    NSString *path = o->have_path ? ns_utf8(o->path) : nil;
    if (path) d[@"path"] = path;
    if (o->full) {
        d[@"startUS"] = @(o->start_us);
        int64_t now = ops->wall_us(ops->ctx);
        if (now > 0 && now >= o->start_us) d[@"uptime"] = @((now - o->start_us) / 1000000);
        d[@"rss"] = @(o->rss);
    }
    if (have_cpu) d[@"cpu"] = @(cpu_pct);
    d[@"complete"] = @(o->complete);
    if (o->complete) {
        NSMutableArray<NSNumber *> *ports = [NSMutableArray arrayWithCapacity:(NSUInteger)o->port_count];
        for (int i = 0; i < o->port_count; i++) [ports addObject:@(o->ports[i])];
        d[@"ports"] = [ports copy];
        d[@"connections"] = @(o->connections);
        if (o->port_count > 0 && o->uid == ops->self_uid) {
            NSString *project = project_name(ops, o->pid);
            if (project) d[@"project"] = project;
        }
    }
    NSString *refusal = SBStudioStopRefusal(ops, o);
    d[@"canStop"] = @(refusal == nil);
    d[@"reason"] = refusal ?: @"Stop asks it to quit gracefully, so it can finish and save its work first.";
    return [d copy];
}

static bool cpu_lookup(const SBStudioCpuHistory *h, const SBStudioObservation *o, uint64_t mono, double *pct) {
    for (int i = 0; i < h->count; i++) {
        const SBStudioCpuSample *s = &h->samples[i];
        if (s->pid != o->pid || s->start_us != o->start_us) continue;
        if (mono <= s->mono_ns || o->cpu_ns < s->cpu_ns) return false;
        uint64_t dw = mono - s->mono_ns;
        if (dw < 50000000ull) return false;
        *pct = (double)(o->cpu_ns - s->cpu_ns) * 100.0 / (double)dw;
        return true;
    }
    return false;
}

NSArray<NSDictionary<NSString *, id> *> *_Nullable SBStudioProcessesWith(const SBStudioProcOps *ops, SBStudioCpuHistory *history) {
    int est = ops->list_pids(ops->ctx, NULL, 0);
    int cap = (est > 0 ? est : 1024) + 256;
    if (cap > 100000) cap = 100000;
    pid_t *pids = (pid_t *)calloc((size_t)cap, sizeof(pid_t));
    SBStudioObservation *obs = (SBStudioObservation *)calloc(1, sizeof(*obs));
    int n = pids && obs ? ops->list_pids(ops->ctx, pids, cap) : -1;
    if (n < 0) {   // unknown is never zero: the caller shows a failure, not an empty list
        free(obs);
        free(pids);
        return nil;
    }
    SBStudioCpuSample *next = (SBStudioCpuSample *)calloc(SB_STUDIO_CPU_CAP, sizeof(*next));
    int next_count = 0;
    uint64_t mono = ops->mono_ns(ops->ctx);
    NSMutableArray<NSDictionary<NSString *, id> *> *out = [NSMutableArray arrayWithCapacity:(NSUInteger)n];
    for (int i = 0; i < n; i++) {
        pid_t pid = pids[i];
        if (pid <= 0 || pid == ops->self_pid) continue;
        if (!SBStudioObserve(ops, pid, obs)) continue;
        double pct = 0;
        bool have_cpu = false;
        if (obs->full) {
            os_unfair_lock_lock(&history->lock);
            have_cpu = cpu_lookup(history, obs, mono, &pct);
            os_unfair_lock_unlock(&history->lock);
            if (next && next_count < SB_STUDIO_CPU_CAP) {
                next[next_count++] = (SBStudioCpuSample){obs->pid, obs->start_us, obs->cpu_ns, mono};
            }
        }
        @autoreleasepool {
            [out addObject:observation_dictionary(ops, obs, pct, have_cpu)];
        }
    }
    if (next) {
        os_unfair_lock_lock(&history->lock);
        memcpy(history->samples, next, (size_t)next_count * sizeof(*next));
        history->count = next_count;
        os_unfair_lock_unlock(&history->lock);
    }
    free(obs);
    free(next);
    free(pids);
    return [out copy];
}

static SBStudioCpuHistory g_live_cpu = {.lock = OS_UNFAIR_LOCK_INIT};

NSArray<NSDictionary<NSString *, id> *> *_Nullable SBStudioProcesses(BOOL demo) {
    if (demo) return SBStudioDemoProcesses();
    SBStudioProcOps ops = SBStudioLiveOps();
    return SBStudioProcessesWith(&ops, &g_live_cpu);
}

BOOL SBStudioStop(NSDictionary<NSString *, id> *snapshot, BOOL demo, NSError **error) {
    if (demo) return SBStudioStopDemo(snapshot, error);
    SBStudioProcOps ops = SBStudioLiveOps();
    return SBStudioStopWith(&ops, snapshot, error);
}
