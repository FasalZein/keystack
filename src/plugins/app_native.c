// AppleScript to one app of a listed extension (plugin_app.blood). ks_app_pin tells who signed an app, ks_app_run starts
// one program with a text on its standard input and ends it with everything it started: in time, or when asked to stop.
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

enum { KS_APP_FAILED = -1, KS_APP_LATE = -2, KS_APP_LARGE = -3, KS_APP_STOPPED = -4, KS_APP_SAID_NO = -5 };

#ifdef __APPLE__
#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>
#include <limits.h>
#include <sys/stat.h>

static bool put_text(CFStringRef text, uint8_t *out, uint64_t cap, uint64_t *at) {
    CFIndex used = 0;
    if (!text || *at >= cap) return false;
    CFRange all = CFRangeMake(0, CFStringGetLength(text));
    if (CFStringGetBytes(text, all, kCFStringEncodingUTF8, 0, false, out + *at, (CFIndex)(cap - *at), &used) != all.length || !used) return false;
    *at += (uint64_t)used;
    return true;
}

// "bundle id, new line, the requirement its signature fulfils". 0 for a link, a file, no or a broken signature, one
// without an author (ad hoc), or a bundle id that is not the signed one.
uint64_t ks_app_pin(const uint8_t *path, uint64_t len, uint8_t *out, uint64_t cap) {
    char name[PATH_MAX], real[PATH_MAX];
    struct stat st;
    if (!len || len >= sizeof name || memchr(path, 0, len)) return 0;
    memcpy(name, path, len);
    name[len] = 0;
    // The real name letter by letter: another letter case is another name in the question.
    if (!realpath(name, real) || strcmp(name, real) || lstat(name, &st) || !S_ISDIR(st.st_mode)) return 0;
    uint64_t at = 0;
    bool ok = false;
    CFURLRef url = CFURLCreateFromFileSystemRepresentation(NULL, path, (CFIndex)len, true);
    SecStaticCodeRef code = NULL;
    CFDictionaryRef info = NULL;
    SecRequirementRef need = NULL;
    CFStringRef words = NULL;
    if (url && !SecStaticCodeCreateWithPath(url, kSecCSDefaultFlags, &code) &&
        !SecStaticCodeCheckValidity(code, kSecCSDoNotValidateResources, NULL) &&
        !SecCodeCopySigningInformation(code, kSecCSSigningInformation, &info) &&
        !SecCodeCopyDesignatedRequirement(code, kSecCSDefaultFlags, &need) && !SecRequirementCopyString(need, kSecCSDefaultFlags, &words)) {
        CFStringRef id = CFDictionaryGetValue(info, kSecCodeInfoIdentifier);
        CFDictionaryRef plist = CFDictionaryGetValue(info, kSecCodeInfoPList);
        CFStringRef bundle = plist && CFGetTypeID(plist) == CFDictionaryGetTypeID() ? CFDictionaryGetValue(plist, kCFBundleIdentifierKey) : NULL;
        CFNumberRef flags = CFDictionaryGetValue(info, kSecCodeInfoFlags);
        uint32_t bits = kSecCodeSignatureAdhoc;
        if (flags) CFNumberGetValue(flags, kCFNumberSInt32Type, &bits);
        ok = id && bundle && CFGetTypeID(bundle) == CFStringGetTypeID() && CFEqual(id, bundle) && !(bits & kSecCodeSignatureAdhoc) &&
             put_text(id, out, cap, &at) && put_text(CFSTR("\n"), out, cap, &at) && put_text(words, out, cap, &at);
    }
    if (words) CFRelease(words);
    if (need) CFRelease(need);
    if (info) CFRelease(info);
    if (code) CFRelease(code);
    if (url) CFRelease(url);
    return ok ? at : 0;
}
#else
uint64_t ks_app_pin(const uint8_t *path, uint64_t len, uint8_t *out, uint64_t cap) {
    (void)path; (void)len; (void)out; (void)cap;
    return 0;
}
#endif

#ifndef _WIN32
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <stdatomic.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static _Atomic uint64_t stopped;

// `job`: end that one. UINT64_MAX: end every one, also those not begun. 0: none.
void ks_app_stop(uint64_t job) { atomic_store(&stopped, job); }

static bool asked_to_stop(uint64_t job) {
    uint64_t s = atomic_load(&stopped);
    return s == UINT64_MAX || (s && s == job);
}

static uint64_t now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000;
}

static bool pipe_of(int fd[2]) {
    if (pipe(fd)) return false;
    for (int i = 0; i < 2; i++) fcntl(fd[i], F_SETFD, FD_CLOEXEC);
    return true;
}
static void shut(int *fd) { if (*fd >= 0) close(*fd); *fd = -1; }

// Reads what is there. false at the end of it. Past `cap` nothing is kept, and `large` says so.
static bool take(int fd, uint8_t *out, uint64_t cap, uint64_t *at, bool *large) {
    uint8_t buf[4096];
    for (;;) {
        ssize_t n = read(fd, buf, sizeof buf);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) return errno == EAGAIN;
        if (!n) return false;
        if ((uint64_t)n > cap - *at) { *large = true; return true; }
        memcpy(out + *at, buf, (size_t)n);
        *at += (uint64_t)n;
    }
}

// The end of what it complained: the reason stands in the last line. false when it closed.
static bool take_end(int fd, uint8_t *out, uint64_t cap, uint64_t *at) {
    uint8_t buf[512];
    for (;;) {
        ssize_t n = read(fd, buf, sizeof buf);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) return errno == EAGAIN;
        if (!n) return false;
        uint64_t drop = *at + (uint64_t)n > cap ? *at + (uint64_t)n - cap : 0;
        memmove(out, out + drop, *at - drop);
        memcpy(out + *at - drop, buf, (size_t)n);
        *at += (uint64_t)n - drop;
    }
}

// argv: each argument with a NUL behind it, the program's full path first. The answer: its length in `out`, or a code
// below 0; KS_APP_SAID_NO has the error text in `out`, with a NUL behind it. The program learns nothing of our environment.
int64_t ks_app_run(uint64_t job, const uint8_t *argv, uint64_t argv_len, const uint8_t *text, uint64_t text_len, uint64_t limit_ms,
                   uint8_t *out, uint64_t cap) {
    char *args[16], *env[] = {"LANG=en_US.UTF-8", "PATH=/usr/bin:/bin", NULL};
    int count = 0;
    if (!argv_len || argv[argv_len - 1] || argv[0] != '/' || cap < 1024 || asked_to_stop(job)) return KS_APP_FAILED;
    for (uint64_t i = 0; i < argv_len; i += strlen((const char *)argv + i) + 1) {
        if (count == 15) return KS_APP_FAILED;
        args[count++] = (char *)argv + i;
    }
    args[count] = NULL;
    // A program that does not read must not end the launcher.
    sigset_t quiet, none, usual;
    sigemptyset(&quiet);
    sigaddset(&quiet, SIGPIPE);
    pthread_sigmask(SIG_BLOCK, &quiet, NULL);
    int in[2] = {-1, -1}, said[2] = {-1, -1}, wrong[2] = {-1, -1};
    int64_t result = KS_APP_FAILED;
    pid_t pid = 0;
    if (!pipe_of(in) || !pipe_of(said) || !pipe_of(wrong)) goto done;
    posix_spawn_file_actions_t files;
    posix_spawnattr_t how;
    posix_spawn_file_actions_init(&files);
    posix_spawnattr_init(&how);
    posix_spawn_file_actions_adddup2(&files, in[0], 0);
    posix_spawn_file_actions_adddup2(&files, said[1], 1);
    posix_spawn_file_actions_adddup2(&files, wrong[1], 2);
    short flags = POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF;
#ifdef __APPLE__
    flags |= POSIX_SPAWN_CLOEXEC_DEFAULT;
#endif
    sigemptyset(&none);
    sigemptyset(&usual);
    sigaddset(&usual, SIGPIPE);
    posix_spawnattr_setflags(&how, flags);
    posix_spawnattr_setpgroup(&how, 0);
    posix_spawnattr_setsigmask(&how, &none);
    posix_spawnattr_setsigdefault(&how, &usual);
    if (posix_spawn(&pid, args[0], &files, &how, args, env)) pid = 0;
    posix_spawn_file_actions_destroy(&files);
    posix_spawnattr_destroy(&how);
    if (!pid) goto done;
    shut(&in[0]); shut(&said[1]); shut(&wrong[1]);
    fcntl(in[1], F_SETFL, O_NONBLOCK);
    fcntl(said[0], F_SETFL, O_NONBLOCK);
    fcntl(wrong[0], F_SETFL, O_NONBLOCK);
    uint8_t why[1024];
    uint64_t sent = 0, got = 0, whys = 0, end = now_ms() + limit_ms;
    bool large = false, over = false;
    int code = 0;
    for (;;) {
        siginfo_t gone = {0};
        // It stays unreaped until its group is ended: the number cannot belong to another program.
        over = !waitid(P_PID, (id_t)pid, &gone, WEXITED | WNOHANG | WNOWAIT) && gone.si_pid == pid;
        if (said[0] >= 0 && !take(said[0], out, cap, &got, &large)) shut(&said[0]);
        if (wrong[0] >= 0 && !take_end(wrong[0], why, sizeof why - 1, &whys)) shut(&wrong[0]);
        if (over) break;
        if (large) { result = KS_APP_LARGE; break; }
        if (asked_to_stop(job)) { result = KS_APP_STOPPED; break; }
        if (now_ms() >= end) { result = KS_APP_LATE; break; }
        if (in[1] >= 0) {
            ssize_t n = sent < text_len ? write(in[1], text + sent, text_len - sent) : 0;
            if (n > 0) sent += (uint64_t)n;
            if (sent == text_len || (n < 0 && errno != EAGAIN && errno != EINTR)) shut(&in[1]);
        }
        struct pollfd wait[3] = {{said[0], POLLIN, 0}, {wrong[0], POLLIN, 0}, {in[1], POLLOUT, 0}};
        poll(wait, 3, 20);
    }
    kill(-pid, SIGKILL);
    while (waitpid(pid, &code, 0) < 0 && errno == EINTR) {}
    if (over) {
        if (large) result = KS_APP_LARGE;
        else if (WIFEXITED(code) && WEXITSTATUS(code) == 0) result = (int64_t)got;
        else {
            memcpy(out, why, whys);
            out[whys] = 0;
            result = KS_APP_SAID_NO;
        }
    }
done:
    for (int i = 0; i < 2; i++) { shut(&in[i]); shut(&said[i]); shut(&wrong[i]); }
    return result;
}
#else
void ks_app_stop(uint64_t job) { (void)job; }
int64_t ks_app_run(uint64_t job, const uint8_t *argv, uint64_t argv_len, const uint8_t *text, uint64_t text_len, uint64_t limit_ms,
                   uint8_t *out, uint64_t cap) {
    (void)job; (void)argv; (void)argv_len; (void)text; (void)text_len; (void)limit_ms; (void)out; (void)cap;
    return KS_APP_FAILED;
}
#endif
