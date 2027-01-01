// Linux: clang -std=c11 -Ilibs/gui2/linux tests/cmdline_linux_test.c -o cmdline && ./cmdline
#define _GNU_SOURCE
#include <assert.h>
#include <stdio.h>
#include <string.h>

// No input during constructor execution: never contact a live daemon.
static char input[8300];
static size_t length;
static FILE *cmdline_open(const char *path, const char *mode) {
    assert(!strcmp(path, "/proc/self/cmdline") && !strcmp(mode, "rb"));
    return length ? fmemopen(input, length, mode) : NULL;
}
#define fopen cmdline_open
#include "../libs/gui2/linux/shell_linux_daemon.c"
#undef fopen

void sb_sh_push_ev(LinuxShell *s, HostEvent ev) { (void)s; (void)ev; }
void sb_sh_wake(LinuxShell *s) { (void)s; }
void gui2_linux_run_doctor(void) { abort(); }

int main(void) {
    LinuxShell shell = {0};
    bool quit = true;
    setenv("SWITCHBLADE_CONTROL_SOCK", "guard", 1);
    sb_sh_parse_cmdline(&shell, &quit);
    assert(!quit && !shell.single_instance);
    unsetenv("SWITCHBLADE_CONTROL_SOCK");
    sb_sh_parse_cmdline(&shell, &quit);
    assert(!quit && shell.single_instance);

    // NUL-separated empty arguments count; the 129th argument is ignored.
    length = sizeof input;
    memcpy(input + 128, "--quit", 7);
    sb_sh_parse_cmdline(&shell, &quit);
    assert(!quit);
    memcpy(input + 127, "--quit", 7);
    sb_sh_parse_cmdline(&shell, &quit);
    assert(quit);

    // The reader supplies the final NUL at byte 8191, truncating the last token.
    memset(input, 'x', sizeof input);
    memcpy(input + 8184, "\0--quitX", 8);
    sb_sh_parse_cmdline(&shell, &quit);
    assert(quit);
    input[8184] = 'x';
    memcpy(input + 8185, "\0--quit", 7);
    sb_sh_parse_cmdline(&shell, &quit);
    assert(!quit);
    return 0;
}
