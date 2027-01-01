// xcrun clang -std=c23 -fobjc-arc -Wall -Wextra -Werror -Ilibs/switchblade_host/mac
//   tests/proc_facts_mac_test.m libs/switchblade_host/mac/studio_process{,_stop}.m -framework Cocoa -o pf
// Only the unreaped child can be signalled. Simulate a protected child by changing one
// observation field, not the decision or the signal implementation.
#import "studio_process_internal.h"
#include <assert.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

static bool protected_child;
static int change;
static bool observe(const SBStudioProcOps *ops, pid_t pid, SBStudioObservation *out) {
    if (!SBStudioObserve(ops, pid, out)) return false;
    if (change == 1) strcpy(out->path, "/opt/demo/new");
    if (change == 2) { out->ports[0] = 3000; out->port_count = 1; }
    if (change == 3) out->connections++;
    if (change == 4) out->uid++;
    if (protected_child) out->system_flag = true;
    return true;
}
#define SBStudioObserve observe
#include "proc_facts_mac.m"
#undef SBStudioObserve

int main(void) {
    @autoreleasepool {
        pid_t child = fork();
        assert(child >= 0);
        if (!child) {
            alarm(15);
            for (;;) pause();
        }
        int64_t start = switchblade_mac_proc_start_us(child);
        assert(start > 0);
        protected_child = true;
        uint64_t polite = switchblade_mac_proc_signal_checked(child, start, 0);
        uint64_t forced = switchblade_mac_proc_signal_checked(child, start, 1);
        protected_child = false;
        if (forced == PF_STOP_SENT || polite == PF_STOP_SENT) {
            waitpid(child, NULL, 0);
            fprintf(stderr, "protected child: polite=%llu force=%llu (expected refused)\n", polite, forced);
            return 1;
        }
        assert(polite == PF_STOP_REFUSED && forced == PF_STOP_REFUSED);
        for (unsigned force = 0; force <= 1; force++) {
            assert(switchblade_mac_proc_signal_checked(child, start + 1, force) == PF_STOP_REUSED);
            // An impossible start makes this probe safe even if the guard regresses.
            assert(switchblade_mac_proc_signal_checked(getppid(), -1, force) == PF_STOP_REFUSED);
        }
        SBStudioProcOps ops = SBStudioLiveOps();
        SBStudioObservation parent = { .pid = getppid(), .uid = geteuid(), .full = true,
                                       .have_path = true, .path = "/opt/demo", .complete = true };
        assert(SBStudioStopRefusal(&ops, &parent));
        SBStudioObservation reviewed;
        assert(SBStudioObserve(&ops, child, &reviewed) && reviewed.complete && reviewed.have_path);
        assert(!reviewed.port_count && !reviewed.connections);
        const uint64_t expected[] = {0, PF_STOP_EXE, PF_STOP_LISTENERS, PF_STOP_CONNECTIONS, PF_STOP_NOT_OWNER};
        for (change = 1; change <= 4; change++) {
            uint64_t rc = switchblade_mac_proc_stop_reviewed(child, start, reviewed.uid, 0,
                (const uint8_t *)reviewed.path, strlen(reviewed.path), NULL, 0);
            if (rc == PF_STOP_SENT) {
                waitpid(child, NULL, 0);
                fprintf(stderr, "change %d at signal: sent instead of refusing\n", change);
                return 1;
            }
            assert(rc == expected[change]);
        }
        change = 0;
        assert(switchblade_mac_proc_stop_reviewed(child, start, reviewed.uid, 0,
                (const uint8_t *)reviewed.path, strlen(reviewed.path), NULL, 0) == PF_STOP_SENT);
        int status;
        assert(waitpid(child, &status, 0) == child && WIFSIGNALED(status) && WTERMSIG(status) == SIGTERM);
        puts("protected child, parent and stale identities refused; matching child exited by SIGTERM");
    }
}
