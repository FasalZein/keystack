// Switchblade Studio: stop policy, confirmed identity-checked graceful stop, and demo data.
// Fails closed: anything protected, foreign, unidentifiable, changed or incompletely observed is
// refused. The only signal ever sent is one SIGTERM; there is no forced kill.
#if !__has_feature(objc_arc)
#error "libs/switchblade_host/mac requires -fobjc-arc"
#endif
#import <Cocoa/Cocoa.h>
#include <errno.h>
#include <signal.h>
#include <string.h>
#include <unistd.h>
#include "studio_process_internal.h"

static const char *const kProtectedPrefixes[] = {
    "/System/", "/usr/libexec/", "/usr/sbin/", "/sbin/", "/Library/Apple/",
};

static bool path_is_protected(const char *path) {
    for (size_t i = 0; i < sizeof(kProtectedPrefixes) / sizeof(kProtectedPrefixes[0]); i++) {
        if (strncmp(path, kProtectedPrefixes[i], strlen(kProtectedPrefixes[i])) == 0) return true;
    }
    return false;
}

NSString *SBStudioStopRefusal(const SBStudioProcOps *ops, const SBStudioObservation *obs) {
    if (obs->pid <= 1) return @"This is a core part of macOS, so Keystack won't stop it.";
    if (obs->pid == ops->self_pid) return @"This is Keystack itself.";
    if (ops->self_pid == getpid() && obs->pid == getppid()) return @"This is the process that launched Keystack.";
    if (obs->uid != ops->self_uid) {
        if (obs->uid < 500) return @"It belongs to the system, so Keystack won't stop it.";
        return @"It belongs to another user, so Keystack won't stop it.";
    }
    if (obs->system_flag) return @"It belongs to the system, so Keystack won't stop it.";
    if (obs->zombie) return @"It has already exited.";
    if (!obs->full) return @"macOS doesn't allow inspecting it, so a stop can't be confirmed.";
    if (!obs->have_path || ![NSString stringWithUTF8String:obs->path]) {
        return @"Its program can't be identified, so a stop can't be confirmed.";
    }
    if (path_is_protected(obs->path)) return @"It is part of macOS, so Keystack won't stop it.";
    if (!obs->complete) return @"Its network activity couldn't be read completely, so a stop can't be confirmed.";
    return nil;
}

// ---------------------------------------------------------------------------------------------
// Snapshot parsing
// ---------------------------------------------------------------------------------------------

typedef struct {
    pid_t pid;
    uid_t uid;
    int64_t start_us;
    bool can_stop;
    bool complete;
    int connections;
    int port_count;
    uint16_t ports[SB_STUDIO_MAX_PORTS];
} StopSnapshot;

static bool integral_number(id v, long long lo, long long hi, long long *out) {
    if (![v isKindOfClass:[NSNumber class]]) return false;
    NSNumber *n = (NSNumber *)v;
    long long x = n.longLongValue;
    if ((double)x != n.doubleValue || x < lo || x > hi) return false;
    *out = x;
    return true;
}

static bool bool_number(id v, bool *out) {
    if (![v isKindOfClass:[NSNumber class]]) return false;
    *out = ((NSNumber *)v).boolValue;
    return true;
}

static bool parse_snapshot(NSDictionary *snap, StopSnapshot *s, NSString *__strong *path) {
    memset(s, 0, sizeof(*s));
    if (![snap isKindOfClass:[NSDictionary class]]) return false;
    long long pid = 0, uid = 0, start = 0, connections = 0;
    if (!integral_number(snap[@"pid"], 1, INT32_MAX, &pid)) return false;
    if (!integral_number(snap[@"uid"], 0, UINT32_MAX, &uid)) return false;
    if (!integral_number(snap[@"startUS"], 1, INT64_MAX / 2, &start)) return false;
    if (!bool_number(snap[@"canStop"], &s->can_stop)) return false;
    if (!bool_number(snap[@"complete"], &s->complete)) return false;
    if (!integral_number(snap[@"connections"], 0, INT32_MAX, &connections)) return false;
    id p = snap[@"path"];
    if (![p isKindOfClass:[NSString class]] || ((NSString *)p).length == 0) return false;
    id ports = snap[@"ports"];
    if (![ports isKindOfClass:[NSArray class]]) return false;
    for (id v in (NSArray *)ports) {
        long long port = 0;
        if (!integral_number(v, 1, 65535, &port)) return false;
        int i = 0;
        while (i < s->port_count && s->ports[i] < port) i++;
        if (i < s->port_count && s->ports[i] == port) continue;
        if (s->port_count >= SB_STUDIO_MAX_PORTS) return false;
        memmove(&s->ports[i + 1], &s->ports[i], (size_t)(s->port_count - i) * sizeof(s->ports[0]));
        s->ports[i] = (uint16_t)port;
        s->port_count++;
    }
    s->pid = (pid_t)pid;
    s->uid = (uid_t)uid;
    s->start_us = (int64_t)start;
    s->connections = (int)connections;
    *path = (NSString *)p;
    return true;
}

static BOOL fail(NSError **error, SBStudioProcessError code, NSString *message) {
    if (error) {
        *error = [NSError errorWithDomain:SBStudioProcessErrorDomain
                                     code:code
                                 userInfo:@{NSLocalizedDescriptionKey: message}];
    }
    return NO;
}

// A snapshot that already says "can't stop" is refused as such, even when other keys are absent.
static bool snapshot_says_no(NSDictionary *snap) {
    if (![snap isKindOfClass:[NSDictionary class]]) return false;
    id v = snap[@"canStop"];
    return [v isKindOfClass:[NSNumber class]] && !((NSNumber *)v).boolValue;
}

static BOOL invalid(NSError **error) {
    return fail(error, SBStudioProcessErrorInvalidSnapshot, @"This process information is no longer valid. Refresh and try again.");
}

// ---------------------------------------------------------------------------------------------
// Stop
// ---------------------------------------------------------------------------------------------

BOOL SBStudioStopWith(const SBStudioProcOps *ops, NSDictionary<NSString *, id> *snapshot, NSError **error) {
    StopSnapshot s;
    NSString *path = nil;
    if (snapshot_says_no(snapshot)) {
        return fail(error, SBStudioProcessErrorNotStoppable, @"Keystack can't stop this process.");
    }
    if (!parse_snapshot(snapshot, &s, &path)) return invalid(error);
    if (!s.can_stop || !s.complete) {
        return fail(error, SBStudioProcessErrorNotStoppable, @"Keystack can't stop this process.");
    }
    SBStudioObservation now;
    if (!SBStudioObserve(ops, s.pid, &now) || now.zombie) {
        return fail(error, SBStudioProcessErrorGone, @"It has already exited.");
    }
    NSString *now_path = now.have_path ? [NSString stringWithUTF8String:now.path] : nil;
    bool same = now.uid == s.uid && now.full && now.start_us == s.start_us && now_path && [now_path isEqualToString:path];
    if (!same) {
        if (now.uid == s.uid && (!now.full || !now_path)) {
            return fail(error, SBStudioProcessErrorIncomplete, @"Keystack can't confirm it is the same process, so it wasn't stopped.");
        }
        return fail(error, SBStudioProcessErrorIdentityChanged, @"That process has exited and its number now belongs to a different one, so nothing was stopped.");
    }
    NSString *refusal = SBStudioStopRefusal(ops, &now);
    if (refusal) {
        SBStudioProcessError code = now.complete ? SBStudioProcessErrorNotStoppable : SBStudioProcessErrorIncomplete;
        return fail(error, code, refusal);
    }
    bool ports_same = now.port_count == s.port_count &&
                      memcmp(now.ports, s.ports, (size_t)s.port_count * sizeof(s.ports[0])) == 0;
    if (!ports_same) {
        return fail(error, SBStudioProcessErrorListenersChanged, @"Its listening ports changed since you confirmed, so it wasn't stopped. Review it again.");
    }
    // The user reviewed what the stop would cut off: any change in active connections, including
    // a first client arriving, needs a fresh review.
    if (now.connections != s.connections) {
        return fail(error, SBStudioProcessErrorConnectionsChanged, @"Its active connections changed since you reviewed it, so it wasn't stopped. Review it again.");
    }
    int rc = ops->send_signal(ops->ctx, s.pid, SIGTERM);
    if (rc == 0) return YES;
    if (rc == ESRCH) return fail(error, SBStudioProcessErrorGone, @"It has already exited.");
    return fail(error, SBStudioProcessErrorSignalFailed, @"macOS didn't allow the quit request.");
}

// ---------------------------------------------------------------------------------------------
// Demo: synthetic data only, never a signal
// ---------------------------------------------------------------------------------------------

static NSString *const kDemoStopReason = @"Stop asks it to quit gracefully, so it can finish and save its work first.";

static NSDictionary *demo_entry(int pid, int uid, NSString *owner, NSString *name, NSString *path, NSString *project,
                                long long uptime, long long rss_mb, double cpu, NSArray<NSNumber *> *ports,
                                NSNumber *connections, NSString *refusal) {
    const long long base_us = 1767008520000000LL; // Match the menu listeners to PROC_DEMO_FACTS.
    NSMutableDictionary *d = [@{
        @"pid": @(pid), @"uid": @(uid), @"owner": owner, @"name": name, @"path": path,
        @"startUS": @(base_us - uptime * 1000000LL), @"uptime": @(uptime), @"rss": @(rss_mb * 1024 * 1024),
        @"cpu": @(cpu), @"canStop": @(refusal == nil), @"reason": refusal ?: kDemoStopReason,
    } mutableCopy];
    if (project) d[@"project"] = project;
    d[@"complete"] = @(ports != nil);
    if (ports) {
        d[@"ports"] = ports;
        d[@"connections"] = connections;
    }
    return [d copy];
}

NSArray<NSDictionary<NSString *, id> *> *SBStudioDemoProcesses(void) {
    return @[
        demo_entry(4821, 501, @"demo", @"node", @"/opt/demo/bin/node", @"demo-storefront", 6000, 182, 3.4, @[@3000], @2, nil),
        demo_entry(5104, 501, @"demo", @"vite", @"/opt/demo/bin/vite", @"demo-dashboard", 6000, 96, 0.6, @[@5173, @24678], @0, nil),
        demo_entry(6211, 501, @"demo", @"bun", @"/opt/demo/bin/bun", @"demo-api", 240, 54, 0.1, @[@8080], @1, nil),
        demo_entry(41388, 501, @"demo", @"postgres", @"/opt/demo/bin/postgres", nil, 6000, 220, 0.8, @[@5432], @3, nil),
        demo_entry(41502, 501, @"demo", @"worker", @"/opt/demo/bin/worker", @"demo-api", 300, 40, 0.0, @[], @0, nil),
        demo_entry(388, 0, @"root", @"demo-helperd", @"/usr/libexec/demo-helperd", nil, 172800, 12, 0.0, nil, nil,
                   @"It belongs to the system, so Keystack won't stop it."),
    ];
}

BOOL SBStudioStopDemo(NSDictionary<NSString *, id> *snapshot, NSError **error) {
    StopSnapshot s;
    NSString *path = nil;
    if (snapshot_says_no(snapshot)) {
        NSString *reason = [snapshot[@"reason"] isKindOfClass:[NSString class]] ? snapshot[@"reason"] : @"Keystack can't stop this process.";
        return fail(error, SBStudioProcessErrorNotStoppable, reason);
    }
    if (!parse_snapshot(snapshot, &s, &path)) return invalid(error);
    for (NSDictionary *d in SBStudioDemoProcesses()) {
        if ([d[@"pid"] intValue] != s.pid || [d[@"startUS"] longLongValue] != s.start_us) continue;
        if (![d[@"canStop"] boolValue] || !s.can_stop) {
            return fail(error, SBStudioProcessErrorNotStoppable, d[@"reason"]);
        }
        return YES;
    }
    return fail(error, SBStudioProcessErrorGone, @"It has already exited.");
}
