// Native fixture: charge anonymous pages outside the VM's own heap accounting.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/wait.h>
#include <signal.h>

uint32_t js_sandbox(void);

static int probe(size_t mib) {
    pid_t child = fork();
    if (child < 0) return -1;
    if (child == 0) {
        if (!js_sandbox()) _exit(2);
        size_t size = mib * 1024 * 1024;
        volatile uint8_t *bytes = malloc(size);
        if (!bytes) _exit(3);
        for (size_t i = 0; i < size; i += 4096) bytes[i] = 1;
        if (mib > 128) pause();
        _exit(0);
    }
    int status;
    for (int i = 0; i < 300; i++) {
        pid_t done = waitpid(child, &status, WNOHANG);
        if (done == child) return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
        usleep(10000);
    }
    kill(child, SIGKILL);
    waitpid(child, NULL, 0);
    return -1;
}

int main(void) {
    int small = probe(8), excess = probe(160);
    printf("sandbox footprint: 8 MiB exit %d; 160 MiB exit %d (expected 0, 77)\n", small, excess);
    return small != 0 || excess != 77;
}
