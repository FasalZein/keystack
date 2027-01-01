// A script stopped at its deadline takes its children with it (own process group). The runner is
// plain POSIX, so this also runs on macOS (fexecve, Linux only, is stubbed out):
//   clang -std=gnu11 -Wall -Werror -Ilibs/gui2/linux -Ilibs/ui/mac -Ilibs/switchblade_host/mac \
//     tests/script_group_linux_test.c -Wl,-undefined,dynamic_lookup -o .build/script_group_linux_test \
//     && .build/script_group_linux_test
#ifdef __APPLE__
#include <unistd.h>
#define fexecve(fd, argv, envp) ((void)(fd), (void)(argv), (void)(envp), -1)
#endif
#include "../libs/gui2/linux/os_linux.c"
#include <assert.h>

// Runs a hanging pipeline and a child that ignores SIGTERM; returns how many are still alive.
static int survivors(bool own_group) {
    char dir[] = "/tmp/sb_script_group_lin_XXXXXX";
    assert(mkdtemp(dir));
    char body[512];
    snprintf(body, sizeof body, "sleep 37 | cat & echo $! > '%s/pids'; sh -c 'trap \"\" TERM; sleep 38; :' & echo $! >> '%s/pids'; wait", dir, dir);
    char *argv[] = { "/bin/sh", "-c", body, NULL };
    bool timed_out = false;
    Gui2LinuxChildOpts opts = { .timeout_ms = 1000, .term_grace_ms = 300, .own_group = own_group, .out_timed_out = &timed_out };
    char out[256];
    int code = 0;
    (void)os_lin_run_checked(argv, &opts, out, sizeof out, &code, NULL);
    assert(timed_out && code == 124);
    usleep(300000);
    char path[600];
    snprintf(path, sizeof path, "%s/pids", dir);
    FILE *f = fopen(path, "r");
    assert(f);
    int alive = 0, seen = 0, p = 0;
    while (fscanf(f, "%d", &p) == 1) {
        seen++;
        if (p > 1 && kill(p, 0) == 0) { alive++; (void)kill(p, SIGKILL); }
    }
    fclose(f);
    assert(seen == 2);
    char cmd[600];
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", dir);
    if (system(cmd) != 0) printf("note: could not remove %s\n", dir);
    return alive;
}

int main(void) {
    int with_group = survivors(true);
    int without = survivors(false);
    printf("own group: %d left; without: %d left\n", with_group, without);
    if (with_group != 0 || without == 0) { printf("FAIL\n"); return 1; }
    printf("script_group_linux_test: ok\n");
    return 0;
}
