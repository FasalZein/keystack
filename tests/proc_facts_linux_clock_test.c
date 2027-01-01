// Build alone on Linux: clang -std=c11 -Wall -Wextra -Werror -pthread tests/proc_facts_linux_clock_test.c -o /tmp/clock && /tmp/clock
// Change only the wall-clock boot estimate, not /proc/<pid>/stat or the machine clock.
#define _GNU_SOURCE
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>

static long long boot = 1700000000;
static FILE *clock_open(const char *path, const char *mode) {
    if (strcmp(path, "/proc/stat")) return fopen(path, mode);
    FILE *f = tmpfile();
    assert(f && fprintf(f, "btime %lld\n", boot) > 0);
    rewind(f);
    return f;
}
#define fopen clock_open
#include "../libs/gui2/linux/os_linux_proc_facts.c"
#undef fopen

static long long scan(pid_t pid) {
    static char buf[8 << 20];
    uint64_t n = switchblade_mac_proc_facts((uint8_t *)buf, sizeof buf - 1);
    assert(n > 0);
    buf[n] = 0;
    char key[32];
    snprintf(key, sizeof key, "\n%d\t", pid);
    char *p = strstr(buf, key);
    assert(p);
    for (int i = 0; i < 4; i++) { p = strchr(p, '\t'); assert(p); p++; }
    return atoll(p);
}

int main(void) {
    pid_t child = fork();
    if (!child) { alarm(10); for (;;) pause(); }
    assert(child > 1);
    long long listed = switchblade_mac_proc_start_us(child);
    assert(listed > 0 && scan(child) == listed);
    boot += 15;
    assert(scan(child) == listed);
    boot -= 30;
    assert(switchblade_mac_proc_signal_checked(child, listed + 1, 0) == PF_STOP_REUSED);
    assert(switchblade_mac_proc_signal_checked(child, listed, 0) == PF_STOP_SENT);
    int status;
    assert(waitpid(child, &status, 0) == child && WIFSIGNALED(status) && WTERMSIG(status) == SIGTERM);
    puts("Clock steps: list, refresh and checked stop agree; stale identity refused");
}
