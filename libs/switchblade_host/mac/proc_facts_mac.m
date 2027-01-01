// macOS process facts for the shared process model, written from the Studio collector
// (SBStudioProcesses, the same data the Ports page shows) in the text form of proc_facts_wire.h,
// and the checked signal behind the reviewed stop and the launcher's Force Quit.
#import "studio_process_internal.h"
#include "../proc_facts_wire.h"
#include <errno.h>
#include <signal.h>
#include <unistd.h>

static long long pf_num(NSDictionary *d, NSString *k) {
    id v = d[k];
    return [v isKindOfClass:NSNumber.class] ? [v longLongValue] : -1;
}

static const char *pf_str(NSDictionary *d, NSString *k) {
    id v = d[k];
    return [v isKindOfClass:NSString.class] && [v length] ? [v UTF8String] : NULL;
}

uint64_t switchblade_mac_proc_facts(uint8_t *buf, uint64_t cap) {
    if (!buf || cap < 64) return 0;
    @autoreleasepool {
        NSArray<NSDictionary *> *procs = SBStudioProcesses(NO);
        if (!procs) return 0;  // the process list could not be read: a failure, not an empty list
        SBStudioProcOps ops = SBStudioLiveOps();
        PfWire w = { buf, cap, 0, true };
        pf_wire_header(&w, (int)getpid(), (unsigned)geteuid());
        // SBStudioProcesses omits the caller. Supply the same parent information
        // that the other hosts provide in their own row, without adding a UI row.
        PfFacts self; pf_facts_init(&self);
        self.pid = getpid(); self.ppid = getppid();
        pf_wire_row(&w, &self);
        for (NSDictionary *p in procs) {
            PfFacts f; pf_facts_init(&f);
            f.pid = pf_num(p, @"pid");
            if (f.pid <= 0) continue;
            struct proc_bsdshortinfo si;
            if (ops.short_info(ops.ctx, (pid_t)f.pid, &si)) f.ppid = si.pbsi_ppid;
            f.uid = pf_num(p, @"uid");
            f.owner = pf_str(p, @"owner");
            f.name = pf_str(p, @"name");
            f.exe = pf_str(p, @"path");
            f.start_us = pf_num(p, @"startUS");
            f.rss = pf_num(p, @"rss");
            id cpu = p[@"cpu"];
            if ([cpu isKindOfClass:NSNumber.class]) f.cpu_x10 = (long long)([cpu doubleValue] * 10.0 + 0.5);
            char cwd[PATH_MAX];
            if (f.uid == (long long)geteuid() && ops.cwd_path(ops.ctx, (pid_t)f.pid, cwd, sizeof cwd)) f.cwd = cwd;
            NSString *reason = [p[@"reason"] isKindOfClass:NSString.class] ? p[@"reason"] : @"";
            BOOL can = [p[@"canStop"] boolValue];
            f.system = f.uid < 0 ? -1 : ((f.uid < 500 || (!can && ([reason containsString:@"system"] || [reason containsString:@"macOS"]))) ? 1 : 0);
            if ([p[@"complete"] boolValue] && [p[@"ports"] isKindOfClass:NSArray.class]) {
                f.listeners_known = true;
                f.conns = pf_num(p, @"connections");
                for (id n in p[@"ports"])
                    if ([n isKindOfClass:NSNumber.class]) pf_facts_listener(&f, 't', "*", [n unsignedIntValue]);
            }
            pf_wire_row(&w, &f);
        }
        return w.ok ? w.len : 0;
    }
}

// Same identity rule as SBStudioStop: pid, start time and owner must still match, and a graceful
// request must pass SBStudioStopRefusal. force (launcher Force Quit) sends SIGKILL only after the same
// identity, owner and protection checks.
static uint64_t pf_signal(uint64_t pid, int64_t start_us, uint64_t force, const PfReview *review) {
    if (pid <= 1 || pid > INT32_MAX || (pid_t)pid == getpid() || (pid_t)pid == getppid()) return PF_STOP_REFUSED;
    @autoreleasepool {
        SBStudioProcOps ops = SBStudioLiveOps();
        SBStudioObservation now;
        if (!SBStudioObserve(&ops, (pid_t)pid, &now)) return review ? PF_STOP_DENIED : PF_STOP_GONE;
        if (now.zombie) return PF_STOP_GONE;
        if (!now.full) return PF_STOP_REFUSED;
        if (now.start_us != start_us) return PF_STOP_REUSED;
        if (now.uid != geteuid()) return PF_STOP_NOT_OWNER;
        if (now.pid != (pid_t)pid) return PF_STOP_REUSED;
        if (review) {
            PfFacts f; pf_facts_init(&f);
            f.uid = now.uid; f.exe = now.have_path ? now.path : NULL;
            f.listeners_known = now.complete; f.conns = now.connections;
            for (int i = 0; i < now.port_count; i++) pf_facts_listener(&f, 't', "*", now.ports[i]);
            uint64_t changed = pf_check_review(review, &f);
            if (changed) return changed;
        }
        if (SBStudioStopRefusal(&ops, &now)) return PF_STOP_REFUSED;
        int rc = kill((pid_t)pid, force ? SIGKILL : SIGTERM) == 0 ? 0 : errno;
        if (rc == 0) return PF_STOP_SENT;
        return rc == ESRCH ? PF_STOP_GONE : PF_STOP_DENIED;
    }
}

uint64_t switchblade_mac_proc_signal_checked(uint64_t pid, int64_t start_us, uint64_t force) {
    return pf_signal(pid, start_us, force, NULL);
}

uint64_t switchblade_mac_proc_stop_reviewed(uint64_t pid, int64_t start_us, uint64_t uid, uint64_t conns,
    const uint8_t *exe, uint64_t exe_len, const uint8_t *listeners, uint64_t listeners_len) {
    const PfReview r = { uid, conns, exe, listeners, exe_len, listeners_len };
    return pf_signal(pid, start_us, 0, &r);
}

int64_t switchblade_mac_proc_start_us(uint64_t pid) {
    if (pid == 0 || pid > INT32_MAX) return -1;
    SBStudioProcOps ops = SBStudioLiveOps();
    SBStudioObservation o;
    if (!SBStudioObserve(&ops, (pid_t)pid, &o) || !o.full) return -1;
    return o.start_us;
}
