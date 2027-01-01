// Standalone POSIX spike, not a library to link into the multithreaded launcher.
// argv[1] is a trusted executable, never a path supplied by a guest. stdin is
// a single request. Hold the entire response until the process exits cleanly.
#define _GNU_SOURCE
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/resource.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static int64_t micros(void) {
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now)) abort();
    return (int64_t)now.tv_sec * 1000000 + now.tv_nsec / 1000;
}

// Both limits are inherited from this disposable single-use supervisor. The
// Linux ceiling includes virtual mappings (Rosetta alone reserves ~410 MiB).
static pid_t launch(char *binary, int output) {
    struct rlimit core = {0, 0};
    if (setrlimit(RLIMIT_CORE, &core)) return -1;
#ifdef __linux__
    struct rlimit memory = {512 << 20, 512 << 20};
    if (setrlimit(RLIMIT_AS, &memory)) return -1;
#endif
    posix_spawnattr_t attr;
    posix_spawn_file_actions_t actions;
    if (posix_spawnattr_init(&attr)) return -1;
    if (posix_spawn_file_actions_init(&actions)) {
        posix_spawnattr_destroy(&attr);
        return -1;
    }
    int rc = posix_spawn_file_actions_adddup2(&actions, output, STDOUT_FILENO);
#ifdef __linux__
    if (!rc) rc = posix_spawn_file_actions_addclosefrom_np(&actions, 3);
#else
    if (!rc) rc = posix_spawnattr_setflags(&attr, POSIX_SPAWN_CLOEXEC_DEFAULT);
    if (!rc) rc = posix_spawn_file_actions_addinherit_np(&actions, STDIN_FILENO);
    if (!rc) rc = posix_spawn_file_actions_addinherit_np(&actions, STDERR_FILENO);
#endif
    char *args[] = {binary, NULL}, *env[] = {NULL};
    pid_t pid = -1;
    if (!rc) rc = posix_spawn(&pid, binary, &actions, &attr, args, env);
    posix_spawn_file_actions_destroy(&actions);
    posix_spawnattr_destroy(&attr);
    return rc ? -1 : pid;
}

static int reject(const char *reason) {
    fprintf(stderr, "Extension: %s\n", reason);
    return 1;
}

int main(int argc, char **argv) {
    int fd[2], status;
    if (argc != 2 || pipe(fd)) return reject("expected a worker executable and an input stream");
    int64_t start = micros(), ready = 0;
    pid_t child = launch(argv[1], fd[1]);
    if (child < 0) return reject("cannot start worker");
    close(fd[1]);

    static unsigned char data[65536 + 2]; // ready byte, view, overflow sentinel
    size_t size = 0;
    struct rusage usage;
    struct pollfd output = {fd[0], POLLIN, 0};
    const char *error = NULL;
    for (;;) {
        int64_t left = start + 1000000 - micros();
        if (left <= 0) { error = "worker timed out"; break; }
        if (output.fd < 0) {
            pid_t result = wait4(child, &status, WNOHANG, &usage);
            if (result > 0) break;
            if (result < 0 && errno != EINTR) return reject("wait failed");
            // stdout may have closed before exit. Keep the deadline in force.
            poll(NULL, 0, 1);
            continue;
        }
        int n = poll(&output, 1, (int)((left + 999) / 1000));
        if (!n || (n < 0 && errno == EINTR)) continue;
        if (n < 0) { error = "poll failed"; break; }
        ssize_t got = read(output.fd, data + size, sizeof data - size);
        if (got < 0 && errno == EINTR) continue;
        if (got < 0) { error = "read failed"; break; }
        if (!got) { output.fd = -1; continue; }
        if (!size) ready = micros();
        size += (size_t)got;
        if (size == sizeof data) { error = "worker output too large"; break; }
    }
    close(fd[0]);
    if (error) {
        kill(child, SIGKILL);
        while (waitpid(child, NULL, 0) < 0 && errno == EINTR) {}
        return reject(error);
    }
    if (WIFSIGNALED(status)) {
        fprintf(stderr, "Extension: worker crashed (signal %d)\n", WTERMSIG(status));
        return 1;
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status)) return reject("worker failed");
    if (size < 2 || data[0] != '+') return reject("invalid worker response");
    if (getenv("EXT_BENCH")) {
        long rss = usage.ru_maxrss;
#ifdef __linux__
        rss *= 1024;
#endif
        fprintf(stderr, "ready_us=%lld result_us=%lld peak_bytes=%ld\n",
                (long long)(ready - start), (long long)(micros() - start), rss);
    }
    return fwrite(data + 1, 1, size - 1, stdout) == size - 1 && !fflush(stdout) ? 0 : 1;
}
