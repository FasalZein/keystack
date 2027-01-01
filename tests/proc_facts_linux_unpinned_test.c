// Build this translation unit alone: model a libc without pidfd numbers.
// A failed pin must not silently degrade into kill(pid) after a separate read.
#define _GNU_SOURCE
#include <sys/syscall.h>
#undef SYS_pidfd_open
#include "../libs/gui2/linux/os_linux_proc_facts.c"
#include <assert.h>
#include <sys/wait.h>

int main(void) {
    pid_t child = fork();
    assert(child >= 0);
    if (!child) {
        alarm(10);
        for (;;) pause();
    }
    long long start = switchblade_mac_proc_start_us(child);
    assert(start > 0);
    uint64_t polite = switchblade_mac_proc_signal_checked(child, start, 0);
    uint64_t force = switchblade_mac_proc_signal_checked(child, start, 1);
    kill(child, SIGKILL);
    assert(waitpid(child, NULL, 0) == child);
    assert(polite == PF_STOP_DENIED && force == PF_STOP_DENIED);
    puts("no pidfd: both requests refused");
}
