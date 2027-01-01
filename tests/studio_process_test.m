// Switchblade Studio process observation and stop. Synthetic processes and a mock stop only; the
// live part observes this test process's own loopback listener and never sends a signal.
// xcrun clang -std=c23 -fobjc-arc -Wall -Wextra -Werror -Ilibs/switchblade_host/mac \
//   tests/studio_process_test.m libs/switchblade_host/mac/studio_process.m \
//   libs/switchblade_host/mac/studio_process_stop.m -framework Cocoa -o .build/test-studio-process \
//   && .build/test-studio-process
#import <Cocoa/Cocoa.h>
#include <arpa/inet.h>
#include <assert.h>
#include <errno.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include "studio_process_internal.h"

#define CHECK(cond) do { if (!(cond)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); abort(); } } while (0)

enum { SOCK_TCP_LISTEN, SOCK_TCP_EST, SOCK_TCP_CLOSING, SOCK_UDP };

typedef struct {
    int kind;
    uint16_t port;
} FakeSock;

typedef struct {
    pid_t pid;
    uid_t uid;
    bool full;           // task info readable (own process)
    bool zombie;
    uint32_t flags;
    int64_t start_us;
    uint64_t rss;
    uint64_t cpu_ticks;
    const char *name;
    const char *path;    // NULL: unreadable
    const char *cwd;
    int nsock;
    FakeSock socks[8];
    int extra_files;     // non-socket descriptors listed before the sockets
    bool fds_fail;
    bool fds_always_full;
    bool sock_fail;
} FakeProc;

typedef struct {
    FakeProc procs[16];
    int n;
    int signals;
    pid_t signal_pid;
    int signal_sig;
    int signal_rc;
    bool list_fail;      // the process list itself cannot be read
    uint64_t mono;
    int64_t wall;
} Fake;

static FakeProc *find(Fake *f, pid_t pid) {
    for (int i = 0; i < f->n; i++) if (f->procs[i].pid == pid) return &f->procs[i];
    return NULL;
}

static int f_list_pids(void *ctx, pid_t *buf, int cap) {
    Fake *f = ctx;
    if (f->list_fail) return -1;
    if (!buf) return f->n;
    int n = f->n < cap ? f->n : cap;
    for (int i = 0; i < n; i++) buf[i] = f->procs[i].pid;
    return n;
}

static bool f_task_info(void *ctx, pid_t pid, struct proc_taskallinfo *out) {
    FakeProc *p = find(ctx, pid);
    if (!p || !p->full) return false;
    out->pbsd.pbi_uid = p->uid;
    out->pbsd.pbi_status = p->zombie ? SZOMB : SRUN;
    out->pbsd.pbi_flags = p->flags;
    out->pbsd.pbi_start_tvsec = (uint64_t)(p->start_us / 1000000);
    out->pbsd.pbi_start_tvusec = (uint64_t)(p->start_us % 1000000);
    snprintf(out->pbsd.pbi_name, sizeof(out->pbsd.pbi_name), "%s", p->name);
    out->ptinfo.pti_resident_size = p->rss;
    out->ptinfo.pti_total_user = p->cpu_ticks;
    out->ptinfo.pti_total_system = 0;
    return true;
}

static bool f_short_info(void *ctx, pid_t pid, struct proc_bsdshortinfo *out) {
    FakeProc *p = find(ctx, pid);
    if (!p) return false;
    out->pbsi_uid = p->uid;
    out->pbsi_status = p->zombie ? SZOMB : SRUN;
    out->pbsi_flags = p->flags;
    snprintf(out->pbsi_comm, sizeof(out->pbsi_comm), "%s", p->name);
    return true;
}

static bool f_exe_path(void *ctx, pid_t pid, char *buf, size_t cap) {
    FakeProc *p = find(ctx, pid);
    if (!p || !p->path) return false;
    snprintf(buf, cap, "%s", p->path);
    return true;
}

static bool f_cwd_path(void *ctx, pid_t pid, char *buf, size_t cap) {
    FakeProc *p = find(ctx, pid);
    if (!p || !p->cwd) return false;
    snprintf(buf, cap, "%s", p->cwd);
    return true;
}

static int f_list_fds(void *ctx, pid_t pid, struct proc_fdinfo *buf, int cap) {
    FakeProc *p = find(ctx, pid);
    if (!p || p->fds_fail) return -1;
    if (p->fds_always_full) {
        for (int i = 0; i < cap; i++) buf[i] = (struct proc_fdinfo){.proc_fd = i, .proc_fdtype = PROX_FDTYPE_VNODE};
        return cap;
    }
    int n = 0;
    for (int i = 0; i < p->extra_files && n < cap; i++) buf[n++] = (struct proc_fdinfo){.proc_fd = i, .proc_fdtype = PROX_FDTYPE_VNODE};
    for (int i = 0; i < p->nsock && n < cap; i++) {
        buf[n++] = (struct proc_fdinfo){.proc_fd = 100000 + i, .proc_fdtype = PROX_FDTYPE_SOCKET};
    }
    return n;
}

static int f_socket_info(void *ctx, pid_t pid, int fd, struct socket_fdinfo *out) {
    FakeProc *p = find(ctx, pid);
    if (!p || p->sock_fail) return -1;
    int i = fd - 100000;
    if (i < 0 || i >= p->nsock) return 0;
    FakeSock s = p->socks[i];
    if (s.kind == SOCK_UDP) {
        out->psi.soi_kind = SOCKINFO_IN;
        out->psi.soi_proto.pri_in.insi_lport = htons(s.port);
        return 1;
    }
    out->psi.soi_kind = SOCKINFO_TCP;
    out->psi.soi_proto.pri_tcp.tcpsi_state = s.kind == SOCK_TCP_LISTEN ? TSI_S_LISTEN
                                           : s.kind == SOCK_TCP_EST  ? TSI_S_ESTABLISHED
                                                                     : TSI_S__CLOSE_WAIT;
    out->psi.soi_proto.pri_tcp.tcpsi_ini.insi_lport = htons(s.port);
    return 1;
}

static bool f_user_name(void *ctx, uid_t uid, char *buf, size_t cap) {
    (void)ctx;
    snprintf(buf, cap, "%s", uid == 0 ? "root" : uid == 501 ? "demo" : "other");
    return true;
}

static bool f_home_dir(void *ctx, char *buf, size_t cap) {
    (void)ctx;
    snprintf(buf, cap, "/Users/demo");
    return true;
}

static bool f_file_exists(void *ctx, const char *path) {
    (void)ctx;
    return strcmp(path, "/Users/demo/code/storefront/package.json") == 0 ||
           strcmp(path, "/Users/demo/.git") == 0; // above-home markers must be ignored
}

static int64_t f_wall_us(void *ctx) { return ((Fake *)ctx)->wall; }
static uint64_t f_mono_ns(void *ctx) { return ((Fake *)ctx)->mono; }
static uint64_t f_ticks(void *ctx, uint64_t t) { (void)ctx; return t; }

static int f_signal(void *ctx, pid_t pid, int sig) {
    Fake *f = ctx;
    f->signals++;
    f->signal_pid = pid;
    f->signal_sig = sig;
    return f->signal_rc;
}

static SBStudioProcOps fake_ops(Fake *f) {
    return (SBStudioProcOps){
        .ctx = f, .self_uid = 501, .self_pid = 999,
        .list_pids = f_list_pids, .task_info = f_task_info, .short_info = f_short_info,
        .exe_path = f_exe_path, .cwd_path = f_cwd_path, .list_fds = f_list_fds,
        .socket_info = f_socket_info, .user_name = f_user_name, .home_dir = f_home_dir,
        .file_exists = f_file_exists, .wall_us = f_wall_us, .mono_ns = f_mono_ns,
        .cpu_ticks_to_ns = f_ticks, .send_signal = f_signal,
    };
}

static const int64_t kStart = 1798700000123456LL;

static FakeProc dev_server(pid_t pid) {
    return (FakeProc){
        .pid = pid, .uid = 501, .full = true, .start_us = kStart, .rss = 64ull << 20, .cpu_ticks = 1000000000ull,
        .name = "node", .path = "/opt/demo/bin/node", .cwd = "/Users/demo/code/storefront/src",
        .nsock = 5, .extra_files = 3,
        .socks = {{SOCK_TCP_LISTEN, 3000}, {SOCK_TCP_LISTEN, 3000}, {SOCK_TCP_EST, 3000}, {SOCK_TCP_EST, 51000}, {SOCK_UDP, 5353}},
    };
}

static Fake *new_fake(void) {
    Fake *f = calloc(1, sizeof(Fake));
    f->wall = kStart + 90 * 1000000LL;
    f->mono = 10ull * 1000000000ull;
    return f;
}

static NSDictionary *entry(NSArray *list, int pid) {
    for (NSDictionary *d in list) if ([d[@"pid"] intValue] == pid) return d;
    return nil;
}

static NSDictionary *snapshot_of(Fake *f, int pid) {
    SBStudioProcOps ops = fake_ops(f);
    SBStudioCpuHistory h = {.lock = OS_UNFAIR_LOCK_INIT};
    return entry(SBStudioProcessesWith(&ops, &h), pid);
}

static NSInteger stop_code(Fake *f, NSDictionary *snap) {
    SBStudioProcOps ops = fake_ops(f);
    NSError *err = nil;
    BOOL ok = SBStudioStopWith(&ops, snap, &err);
    if (ok) { CHECK(err == nil); return 0; }
    CHECK([err.domain isEqualToString:SBStudioProcessErrorDomain]);
    CHECK(err.localizedDescription.length > 0);
    return err.code;
}

static void test_listing(void) {
    Fake *f = new_fake();
    f->procs[f->n++] = dev_server(4100);
    f->procs[f->n++] = (FakeProc){.pid = 4200, .uid = 502, .full = false, .name = "foreign", .path = "/opt/demo/bin/foreign"};
    f->procs[f->n++] = (FakeProc){.pid = 4300, .uid = 0, .full = false, .name = "rootd"};
    f->procs[f->n++] = (FakeProc){.pid = 4400, .uid = 501, .full = true, .start_us = kStart, .name = "agent", .path = "/System/Library/demo-agent"};
    FakeProc broken = dev_server(4500); broken.sock_fail = true; f->procs[f->n++] = broken;
    FakeProc nopath = dev_server(4600); nopath.path = NULL; f->procs[f->n++] = nopath;
    f->procs[f->n++] = (FakeProc){.pid = 999, .uid = 501, .full = true, .start_us = kStart, .name = "self", .path = "/opt/demo/self"};
    FakeProc many = dev_server(4700); many.extra_files = 300; f->procs[f->n++] = many;
    FakeProc full = dev_server(4800); full.fds_always_full = true; f->procs[f->n++] = full;
    FakeProc zombie = dev_server(4900); zombie.zombie = true; f->procs[f->n++] = zombie;
    FakeProc idle = dev_server(5000); idle.nsock = 0; idle.cwd = "/Users/demo"; f->procs[f->n++] = idle;
    FakeProc sysflag = dev_server(5100); sysflag.flags = PROC_FLAG_SYSTEM; f->procs[f->n++] = sysflag;
    FakeProc fdfail = dev_server(5200); fdfail.fds_fail = true; f->procs[f->n++] = fdfail;

    SBStudioProcOps ops = fake_ops(f);
    SBStudioCpuHistory h = {.lock = OS_UNFAIR_LOCK_INIT};
    NSArray *list = SBStudioProcessesWith(&ops, &h);
    CHECK(entry(list, 999) == nil);

    NSDictionary *d = entry(list, 4100);
    CHECK([d[@"ports"] isEqual:@[@3000]]);
    CHECK([d[@"connections"] intValue] == 2);
    CHECK([d[@"complete"] boolValue] && [d[@"canStop"] boolValue]);
    CHECK([d[@"project"] isEqualToString:@"storefront"]);
    CHECK([d[@"owner"] isEqualToString:@"demo"] && [d[@"name"] isEqualToString:@"node"]);
    CHECK([d[@"path"] isEqualToString:@"/opt/demo/bin/node"]);
    CHECK([d[@"startUS"] longLongValue] == kStart && [d[@"uptime"] intValue] == 90);
    CHECK([d[@"rss"] unsignedLongLongValue] == (64ull << 20));
    CHECK(d[@"cpu"] == nil); // no previous sample: unknown, not zero
    CHECK([d[@"reason"] length] > 0);

    for (NSNumber *pid in @[@4200, @4300]) {
        NSDictionary *e = entry(list, pid.intValue);
        CHECK(e && ![e[@"complete"] boolValue] && ![e[@"canStop"] boolValue]);
        CHECK(e[@"ports"] == nil && e[@"connections"] == nil && e[@"startUS"] == nil && e[@"rss"] == nil);
    }
    CHECK([entry(list, 4200)[@"reason"] containsString:@"another user"]);
    CHECK([entry(list, 4300)[@"reason"] containsString:@"system"]);
    CHECK(![entry(list, 4400)[@"canStop"] boolValue] && [entry(list, 4400)[@"reason"] containsString:@"macOS"]);
    NSDictionary *b = entry(list, 4500);
    CHECK(![b[@"complete"] boolValue] && ![b[@"canStop"] boolValue] && b[@"ports"] == nil);
    CHECK(![entry(list, 4600)[@"canStop"] boolValue] && entry(list, 4600)[@"path"] == nil);
    CHECK([entry(list, 4700)[@"ports"] isEqual:@[@3000]] && [entry(list, 4700)[@"complete"] boolValue]);
    CHECK(![entry(list, 4800)[@"complete"] boolValue] && ![entry(list, 4800)[@"canStop"] boolValue]);
    CHECK(![entry(list, 4900)[@"canStop"] boolValue]);
    NSDictionary *idleD = entry(list, 5000);
    CHECK([idleD[@"ports"] isEqual:@[]] && [idleD[@"connections"] intValue] == 0 && idleD[@"project"] == nil);
    CHECK([idleD[@"canStop"] boolValue]);
    CHECK(![entry(list, 5100)[@"canStop"] boolValue]);
    CHECK(![entry(list, 5200)[@"complete"] boolValue] && entry(list, 5200)[@"ports"] == nil);

    // Second sample 1 s later with 0.5 s more CPU: 50 %.
    f->mono += 1000000000ull;
    find(f, 4100)->cpu_ticks += 500000000ull;
    NSArray *again = SBStudioProcessesWith(&ops, &h);
    CHECK(fabs([entry(again, 4100)[@"cpu"] doubleValue] - 50.0) < 0.001);
    CHECK(entry(again, 4200)[@"cpu"] == nil);
    // Recycled PID (new start time) gets no CPU from the old process.
    find(f, 4700)->start_us += 1;
    f->mono += 1000000000ull;
    CHECK(entry(SBStudioProcessesWith(&ops, &h), 4700)[@"cpu"] == nil);
    free(f);
}

static void test_stop_paths(void) {
    Fake *f = new_fake();
    f->procs[f->n++] = dev_server(4100);
    NSDictionary *snap = snapshot_of(f, 4100);
    CHECK(stop_code(f, snap) == 0);
    CHECK(f->signals == 1 && f->signal_pid == 4100 && f->signal_sig == SIGTERM);

    // Ports given in another order, with duplicates, are the same listener set.
    NSMutableDictionary *m = [snap mutableCopy];
    m[@"ports"] = @[@3000, @3000];
    CHECK(stop_code(f, m) == 0 && f->signals == 2);

    f->signals = 0;
    FakeProc *p = find(f, 4100);
    p->start_us += 1;
    CHECK(stop_code(f, snap) == SBStudioProcessErrorIdentityChanged);
    p->start_us -= 1;
    p->path = "/opt/demo/bin/other";
    CHECK(stop_code(f, snap) == SBStudioProcessErrorIdentityChanged);
    p->path = "/opt/demo/bin/node";
    p->uid = 502; p->full = false;
    CHECK(stop_code(f, snap) == SBStudioProcessErrorIdentityChanged);
    p->uid = 501; p->full = true;
    p->socks[p->nsock++] = (FakeSock){SOCK_TCP_LISTEN, 9229};
    CHECK(stop_code(f, snap) == SBStudioProcessErrorListenersChanged);
    p->nsock = 0;
    CHECK(stop_code(f, snap) == SBStudioProcessErrorListenersChanged);
    // Connection count changed after review: any change, also 0 -> positive, needs a new review.
    *p = dev_server(4100);
    p->socks[p->nsock++] = (FakeSock){SOCK_TCP_EST, 3000};
    CHECK(stop_code(f, snap) == SBStudioProcessErrorConnectionsChanged);
    *p = dev_server(4100);
    p->socks[2].kind = SOCK_TCP_CLOSING; // 2 -> 1 established
    CHECK(stop_code(f, snap) == SBStudioProcessErrorConnectionsChanged);
    *p = dev_server(4100);
    p->nsock = 2; // listeners only: 0 established
    NSDictionary *idle = snapshot_of(f, 4100);
    CHECK([idle[@"connections"] intValue] == 0 && [idle[@"canStop"] boolValue]);
    p->socks[p->nsock++] = (FakeSock){SOCK_TCP_EST, 3000};
    CHECK(stop_code(f, idle) == SBStudioProcessErrorConnectionsChanged);
    p->nsock = 2;
    CHECK(f->signals == 0);
    CHECK(stop_code(f, idle) == 0 && f->signals == 1);
    f->signals = 0;
    for (id bad in @[@-1, @1.5, @"0", @[@0], [NSNull null]]) {
        NSMutableDictionary *m = [idle mutableCopy];
        m[@"connections"] = bad;
        CHECK(stop_code(f, m) == SBStudioProcessErrorInvalidSnapshot);
    }
    NSMutableDictionary *noConn = [idle mutableCopy];
    [noConn removeObjectForKey:@"connections"];
    CHECK(stop_code(f, noConn) == SBStudioProcessErrorInvalidSnapshot);
    CHECK(f->signals == 0);
    *p = dev_server(4100);
    p->sock_fail = true;
    CHECK(stop_code(f, snap) == SBStudioProcessErrorIncomplete);
    p->sock_fail = false;
    p->path = NULL;
    CHECK(stop_code(f, snap) == SBStudioProcessErrorIncomplete);
    p->path = "/opt/demo/bin/node";
    p->flags = PROC_FLAG_SYSTEM;
    CHECK(stop_code(f, snap) == SBStudioProcessErrorNotStoppable);
    p->flags = 0;
    p->zombie = true;
    CHECK(stop_code(f, snap) == SBStudioProcessErrorGone);
    p->zombie = false;
    CHECK(f->signals == 0);

    f->signal_rc = ESRCH;
    CHECK(stop_code(f, snap) == SBStudioProcessErrorGone);
    f->signal_rc = EPERM;
    CHECK(stop_code(f, snap) == SBStudioProcessErrorSignalFailed);
    f->signal_rc = 0;
    f->signals = 0;

    f->n = 0;
    CHECK(stop_code(f, snap) == SBStudioProcessErrorGone);
    CHECK(f->signals == 0);
    free(f);
}

static void test_stop_rejects_forged_or_invalid(void) {
    Fake *f = new_fake();
    f->procs[f->n++] = dev_server(4100);
    f->procs[f->n++] = (FakeProc){.pid = 4400, .uid = 501, .full = true, .start_us = kStart, .name = "agent",
                                  .path = "/System/Library/demo-agent", .nsock = 0};
    f->procs[f->n++] = (FakeProc){.pid = 1, .uid = 0, .full = false, .name = "launchd", .path = "/sbin/launchd"};
    NSDictionary *good = snapshot_of(f, 4100);
    NSDictionary *protected = snapshot_of(f, 4400);
    CHECK(![protected[@"canStop"] boolValue]);
    CHECK(stop_code(f, protected) == SBStudioProcessErrorNotStoppable);
    NSMutableDictionary *forged = [protected mutableCopy];
    forged[@"canStop"] = @YES;
    CHECK(stop_code(f, forged) == SBStudioProcessErrorNotStoppable);
    NSMutableDictionary *pid1 = [good mutableCopy];
    pid1[@"pid"] = @1;
    CHECK(stop_code(f, pid1) == SBStudioProcessErrorIdentityChanged);

    NSArray *bad = @[
        @{}, @{@"pid": @"4100"}, @{@"canStop": @YES},
    ];
    for (NSDictionary *d in bad) CHECK(stop_code(f, d) == SBStudioProcessErrorInvalidSnapshot);
    NSArray *keys = @[@"pid", @"uid", @"startUS", @"path", @"ports", @"connections", @"complete", @"canStop"];
    for (NSString *k in keys) {
        NSMutableDictionary *m = [good mutableCopy];
        [m removeObjectForKey:k];
        CHECK(stop_code(f, m) == SBStudioProcessErrorInvalidSnapshot);
        m = [good mutableCopy];
        m[k] = [k isEqualToString:@"path"] ? (id)@7 : (id)@"x";
        CHECK(stop_code(f, m) == SBStudioProcessErrorInvalidSnapshot);
    }
    for (id ports in @[@[@0], @[@70000], @[@"3000"], @[@3000.5], @"3000"]) {
        NSMutableDictionary *m = [good mutableCopy];
        m[@"ports"] = ports;
        CHECK(stop_code(f, m) == SBStudioProcessErrorInvalidSnapshot);
    }
    NSMutableDictionary *incomplete = [good mutableCopy];
    incomplete[@"complete"] = @NO;
    CHECK(stop_code(f, incomplete) == SBStudioProcessErrorNotStoppable);
    CHECK(stop_code(f, (NSDictionary *)(id)@[]) == SBStudioProcessErrorInvalidSnapshot);
    CHECK(f->signals == 0);
    free(f);
}

// Property: across random changes between confirmation and stop, a signal is sent exactly when
// nothing about identity, listeners or stoppability changed, and it is always one SIGTERM.
static uint64_t rng_state = 0x9e3779b97f4a7c15ull;
static uint32_t rnd(void) {
    rng_state ^= rng_state << 13; rng_state ^= rng_state >> 7; rng_state ^= rng_state << 17;
    return (uint32_t)rng_state;
}

static void test_stop_property(void) {
    for (int iter = 0; iter < 5000; iter++) {
        Fake *f = new_fake();
        FakeProc base = dev_server(4100 + (pid_t)(rnd() % 1000));
        base.nsock = (int)(rnd() % 6);
        for (int i = 0; i < base.nsock; i++) base.socks[i] = (FakeSock){(int)(rnd() % 4), (uint16_t)(1 + rnd() % 4)};
        f->procs[f->n++] = base;
        NSDictionary *snap = snapshot_of(f, base.pid);
        bool stoppable = [snap[@"canStop"] boolValue];
        FakeProc *p = &f->procs[0];
        bool expect_signal = stoppable;
        uint32_t change = rnd() % 12;
        switch (change) {
            case 0: break;
            case 1: p->start_us += 1 + rnd() % 5; expect_signal = false; break;
            case 2: p->path = "/opt/demo/bin/imposter"; expect_signal = false; break;
            case 3: p->uid = 502; expect_signal = false; break;
            case 4: p->sock_fail = true; if (p->nsock > 0) expect_signal = false; break; // unreadable socket
            case 5: p->path = "/usr/libexec/demo"; expect_signal = false; break;
            case 6: p->zombie = true; expect_signal = false; break;
            case 7: f->n = 0; expect_signal = false; break;
            case 8: p->socks[p->nsock++] = (FakeSock){SOCK_TCP_LISTEN, 60000}; expect_signal = false; break;
            case 9: p->socks[p->nsock++] = (FakeSock){SOCK_TCP_EST, 60001}; expect_signal = false; break;
            case 10: { // a connection closed, if there was one
                for (int i = 0; i < p->nsock; i++) {
                    if (p->socks[i].kind == SOCK_TCP_EST) { p->socks[i].kind = SOCK_TCP_CLOSING; expect_signal = false; break; }
                }
                break;
            }
            case 11: p->socks[p->nsock++] = (FakeSock){SOCK_UDP, 60002}; break; // not TCP: no change
        }
        NSInteger code = stop_code(f, snap);
        if ((code == 0) != expect_signal) fprintf(stderr, "iter %d change %u code %ld\n", iter, change, (long)code);
        CHECK((code == 0) == expect_signal);
        CHECK(f->signals == (expect_signal ? 1 : 0));
        if (f->signals) CHECK(f->signal_sig == SIGTERM && f->signal_pid == base.pid);
        free(f);
    }
}

static void test_demo(void) {
    NSArray *list = SBStudioProcesses(YES);
    CHECK(list.count >= 5);
    bool saw_unused = false, saw_refused = false;
    for (NSDictionary *d in list) {
        CHECK([d[@"pid"] isKindOfClass:[NSNumber class]] && [d[@"canStop"] isKindOfClass:[NSNumber class]]);
        CHECK([d[@"complete"] isKindOfClass:[NSNumber class]] && [d[@"reason"] length] > 0);
        CHECK(([d[@"complete"] boolValue]) == (d[@"ports"] != nil));
        CHECK(![d[@"path"] hasPrefix:@"/Users/"]);
        if (d[@"ports"] && [d[@"ports"] count] == 0) saw_unused = true;
        NSError *err = nil;
        BOOL ok = SBStudioStop(d, YES, &err);
        CHECK(ok == [d[@"canStop"] boolValue]);
        if (!ok) { saw_refused = true; CHECK(err.code == SBStudioProcessErrorNotStoppable); }
    }
    CHECK(saw_unused && saw_refused);
    NSMutableDictionary *gone = [list[0] mutableCopy];
    gone[@"pid"] = @77777;
    NSError *err = nil;
    CHECK(!SBStudioStop(gone, YES, &err) && err.code == SBStudioProcessErrorGone);
    CHECK(!SBStudioStop(@{}, YES, &err) && err.code == SBStudioProcessErrorInvalidSnapshot);
}

// Live, harmless: this process's own loopback listener and one loopback connection to it.
static void test_live_self(void) {
    int ls = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(ls >= 0);
    struct sockaddr_in a = {.sin_len = sizeof(a), .sin_family = AF_INET, .sin_port = 0};
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    CHECK(bind(ls, (struct sockaddr *)&a, sizeof(a)) == 0 && listen(ls, 4) == 0);
    socklen_t al = sizeof(a);
    CHECK(getsockname(ls, (struct sockaddr *)&a, &al) == 0);
    uint16_t port = ntohs(a.sin_port);
    int cs = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(cs >= 0 && connect(cs, (struct sockaddr *)&a, sizeof(a)) == 0);
    int as = accept(ls, NULL, NULL);
    CHECK(as >= 0);

    SBStudioProcOps ops = SBStudioLiveOps();
    SBStudioObservation o;
    CHECK(SBStudioObserve(&ops, getpid(), &o));
    CHECK(o.full && o.uid == getuid() && o.have_path && o.complete);
    CHECK(o.start_us > 1600000000000000LL && o.rss > 0);
    bool found = false;
    for (int i = 0; i < o.port_count; i++) found |= o.ports[i] == port;
    CHECK(found && o.connections >= 2);
    CHECK([SBStudioStopRefusal(&ops, &o) containsString:@"Keystack"]);

    NSArray *list = SBStudioProcesses(NO);
    CHECK(list.count > 0 && entry(list, getpid()) == nil);
    for (NSDictionary *d in list) {
        CHECK([d[@"pid"] intValue] > 0);
        bool complete = [d[@"complete"] boolValue];
        CHECK(complete == (d[@"ports"] != nil) && complete == (d[@"connections"] != nil));
        if ([d[@"canStop"] boolValue]) CHECK(complete && [d[@"uid"] unsignedIntValue] == getuid() && d[@"path"] && d[@"startUS"]);
    }
    NSError *err = nil;
    CHECK(!SBStudioStop(@{}, NO, &err) && err.code == SBStudioProcessErrorInvalidSnapshot);
    close(as);
    close(cs);
    close(ls);
}

// Unknown is never zero: a process list that cannot be read is a failure (nil), not an empty list.
static void test_list_failure(void) {
    Fake *f = new_fake();
    f->procs[f->n++] = dev_server(4100);
    f->list_fail = true;
    SBStudioProcOps ops = fake_ops(f);
    SBStudioCpuHistory h = {.lock = OS_UNFAIR_LOCK_INIT};
    CHECK(SBStudioProcessesWith(&ops, &h) == nil);
    f->list_fail = false;
    NSArray *ok = SBStudioProcessesWith(&ops, &h);
    CHECK(ok.count == 1 && entry(ok, 4100) != nil);
    free(f);
    printf("ok list failure is reported as nil, not as no processes\n");
}

int main(void) {
    @autoreleasepool {
        test_list_failure();
        test_listing();
        test_stop_paths();
        test_stop_rejects_forged_or_invalid();
        test_stop_property();
        test_demo();
        test_live_self();
    }
    printf("studio_process: all tests passed\n");
    return 0;
}
