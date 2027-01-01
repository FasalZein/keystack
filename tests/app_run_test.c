// The runner of AppleScript with made-up programs in place of osascript. It never sends anything to an app.
// macOS: cc -Wall -Wextra tests/app_run_test.c -framework CoreFoundation -framework Security -o /tmp/app-run && /tmp/app-run
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include "../src/plugins/app_native.c"

static uint8_t out[65536];
static int64_t run(const char *script, const uint8_t *text, uint64_t n, uint64_t ms, uint64_t job) {
    char argv[2048];
    int len = snprintf(argv, sizeof argv, "/bin/sh%c-c%c%s", 0, 0, script) + 1;
    memset(out, 0, sizeof out);
    return ks_app_run(job, (const uint8_t *)argv, (uint64_t)len, text, n, ms, out, sizeof out);
}
static void *stop_soon(void *job) { usleep(200000); ks_app_stop((uint64_t)(uintptr_t)job); return NULL; }

int main(void) {
    static uint8_t big[200000];
    memset(big, 'x', sizeof big);
    assert(run("cat", (const uint8_t *)"hello", 5, 5000, 1) == 5 && !memcmp(out, "hello", 5));
    assert(run("cat >/dev/null; echo done", big, sizeof big, 5000, 1) == 5);
    // It does not read, and we live on.
    assert(run("exec 0<&-; echo x", big, sizeof big, 5000, 1) == 2);
    assert(run("cat", big, sizeof big, 5000, 1) == KS_APP_LARGE);
    assert(run("echo no >&2; exit 1", NULL, 0, 5000, 1) == KS_APP_SAID_NO && !strcmp((char *)out, "no\n"));
    assert(run("head -c 100000 /dev/zero | tr '\\0' x >&2; echo; echo why >&2; exit 1", NULL, 0, 5000, 1) == KS_APP_SAID_NO && strlen((char *)out) == 1023 && strstr((char *)out, "xwhy\n"));
    // Nothing of our environment.
    setenv("KS_PRIVATE", "secret", 1);
    assert(run("env", NULL, 0, 5000, 1) > 0 && !strstr((char *)out, "secret") && !strstr((char *)out, "HOME="));
    // In time, with what it started.
    char mark[64], script[256];
    snprintf(mark, sizeof mark, "/tmp/ks-app-run-%d", getpid());
    snprintf(script, sizeof script, "(sleep 1; echo late > %s) & sleep 30", mark);
    uint64_t t = now_ms();
    assert(run(script, NULL, 0, 300, 1) == KS_APP_LATE && now_ms() - t < 900);
    usleep(1300000);
    assert(access(mark, F_OK));
    snprintf(script, sizeof script, "(sleep 1; echo late > %s) & echo ok", mark);
    assert(run(script, NULL, 0, 5000, 1) == 3);
    usleep(1300000);
    assert(access(mark, F_OK));
    // Stopped by its number only.
    pthread_t other;
    pthread_create(&other, NULL, stop_soon, (void *)(uintptr_t)7);
    t = now_ms();
    assert(run("sleep 30", NULL, 0, 5000, 7) == KS_APP_STOPPED && now_ms() - t < 1000);
    pthread_join(other, NULL);
    assert(run("echo ok", NULL, 0, 5000, 8) == 3);
    ks_app_stop(UINT64_MAX);
    assert(run("echo ok", NULL, 0, 5000, 8) == KS_APP_FAILED);
    ks_app_stop(0);
    assert(ks_app_run(1, (const uint8_t *)"/nowhere/x", 11, NULL, 0, 100, out, sizeof out) == KS_APP_FAILED);
#ifdef __APPLE__
    const char *music = "/System/Applications/Music.app";
    uint64_t n = ks_app_pin((const uint8_t *)music, strlen(music), out, sizeof out - 1);
    assert(n);
    out[n] = 0;
    assert(!strncmp((char *)out, "com.apple.Music\n", 16) && strstr((char *)out, "anchor apple"));
    for (int i = 0; i < 4; i++) {
        const char *bad[] = {"/System/Applications/music.app", "/System/Applications/../Applications/Music.app", "/bin/ls", "/System/Applications/None.app"};
        assert(!ks_app_pin((const uint8_t *)bad[i], strlen(bad[i]), out, sizeof out));
    }
#endif
    puts("app run: ok");
}
