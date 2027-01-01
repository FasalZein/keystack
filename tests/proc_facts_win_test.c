// Real run of the Windows process backend (libs/switchblade_host/win/proc_facts_win.c) against a
// console child this test starts itself (this same exe with "listen"). No windows, no network
// beyond 127.0.0.1. Signals and termination reach only that child.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../libs/switchblade_host/proc_facts_wire.h"

uint64_t switchblade_mac_proc_facts(uint8_t *buf, uint64_t cap);
uint64_t switchblade_mac_proc_stop_reviewed(uint64_t pid, int64_t start_us, uint64_t uid, uint64_t conns,
    const uint8_t *exe, uint64_t exe_len, const uint8_t *listeners, uint64_t listeners_len);
uint64_t switchblade_mac_proc_signal_checked(uint64_t pid, int64_t start_us, uint64_t force);
int64_t switchblade_mac_proc_start_us(uint64_t pid);

static int child_main(DWORD parent) {
    // Impossible start: this cannot signal the parent even without the guard.
    assert(parent > 4);
    for (unsigned force = 0; force <= 1; force++)
        assert(switchblade_mac_proc_signal_checked(parent, -1, force) == PF_STOP_REFUSED);
    WSADATA wd; WSAStartup(MAKEWORD(2, 2), &wd);
    SOCKET s = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a = { .sin_family = AF_INET };
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(s, (struct sockaddr *)&a, sizeof a) || listen(s, 4)) return 2;
    int n = sizeof a; getsockname(s, (struct sockaddr *)&a, &n);
    printf("%u\n", ntohs(a.sin_port)); fflush(stdout);
    Sleep(60000);
    return 0;
}

static char g_buf[8 << 20];

// The launcher worker can overlap a refresh in Ports. Each call owns its output.
static DWORD WINAPI read_concurrently(void *unused) {
    (void)unused;
    uint8_t *buf = malloc(sizeof g_buf);
    assert(buf);
    for (int i = 0; i < 3; ++i) {
        uint64_t n = switchblade_mac_proc_facts(buf, sizeof g_buf);
        assert(n >= 6 && !memcmp(buf, "facts\t", 6));
    }
    free(buf);
    return 0;
}

static bool row_of(DWORD pid, char *row, size_t cap) {
    uint64_t n = switchblade_mac_proc_facts((uint8_t *)g_buf, sizeof g_buf - 1);
    assert(n > 0);
    g_buf[n] = 0;
    assert(strncmp(g_buf, "facts\t", 6) == 0);
    char key[32]; snprintf(key, sizeof key, "\n%lu\t", (unsigned long)pid);
    char *at = strstr(g_buf, key);
    if (!at) return false;
    at++;
    size_t len = strcspn(at, "\n");
    if (len >= cap) len = cap - 1;
    memcpy(row, at, len); row[len] = 0;
    return true;
}

static void field(const char *row, int i, char *out, size_t cap) {
    const char *p = row;
    for (int k = 0; k < i; k++) { p = strchr(p, '\t'); assert(p); p++; }
    size_t l = strcspn(p, "\t");
    if (l >= cap) l = cap - 1;
    memcpy(out, p, l); out[l] = 0;
}

int main(int argc, char **argv) {
    if (argc == 3 && strcmp(argv[1], "listen") == 0) return child_main(strtoul(argv[2], NULL, 10));
    HANDLE worker = CreateThread(NULL, 0, read_concurrently, NULL, 0, NULL);
    assert(worker);
    read_concurrently(NULL);
    assert(WaitForSingleObject(worker, 30000) == WAIT_OBJECT_0);
    CloseHandle(worker);
    char exe[MAX_PATH]; GetModuleFileNameA(NULL, exe, MAX_PATH);
    char cmd[MAX_PATH + 32]; snprintf(cmd, sizeof cmd, "\"%s\" listen %lu", exe, (unsigned long)GetCurrentProcessId());
    SECURITY_ATTRIBUTES sa = { sizeof sa, NULL, TRUE };
    HANDLE rd, wr; assert(CreatePipe(&rd, &wr, &sa, 0));
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOA si = { .cb = sizeof si, .dwFlags = STARTF_USESTDHANDLES, .hStdOutput = wr, .hStdError = wr };
    PROCESS_INFORMATION pi;
    assert(CreateProcessA(NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi));
    CloseHandle(wr);
    char line[32] = {0}; DWORD got = 0;
    assert(ReadFile(rd, line, sizeof line - 1, &got, NULL) && got > 0);
    unsigned port = (unsigned)atoi(line);
    DWORD pid = pi.dwProcessId;

    char row[4096], f[2048], want[64];
    assert(row_of(pid, row, sizeof row));
    field(row, 3, f, sizeof f); assert(strcmp(f, "?") != 0);                      // owner name
    field(row, 4, f, sizeof f); long long start = atoll(f); assert(start > 0);
    assert(start == switchblade_mac_proc_start_us(pid));
    field(row, 9, f, sizeof f); assert(strstr(f, ".exe") != NULL);                  // executable
    field(row, 10, f, sizeof f); assert(strcmp(f, "?") == 0);                       // working folder unknown
    field(row, 12, f, sizeof f);
    snprintf(want, sizeof want, "4|127.0.0.1|%u", port);
    assert(strstr(f, want) != NULL);
    printf("found pid %lu: %s\n", (unsigned long)pid, f);

    char path[2048], owner[32];
    field(row, 9, path, sizeof path);
    field(row, 2, owner, sizeof owner);
    uint64_t uid = strtoull(owner, NULL, 10);
    assert(switchblade_mac_proc_stop_reviewed(pid, start, uid, 0,
        (const uint8_t *)path, strlen(path), NULL, 0) == PF_STOP_LISTENERS);

    // A reused pid (other start) is refused for the stop and for Force Quit.
    assert(switchblade_mac_proc_signal_checked(pid, start + 1, 0) == PF_STOP_REUSED);
    assert(switchblade_mac_proc_signal_checked(pid, start + 1, 1) == PF_STOP_REUSED);
    // A windowless console process has no graceful way: refused, not killed.
    assert(switchblade_mac_proc_stop_reviewed(pid, start, uid, 0,
        (const uint8_t *)path, strlen(path), (const uint8_t *)f, strlen(f)) == PF_STOP_NO_GRACEFUL);
    assert(WaitForSingleObject(pi.hProcess, 200) == WAIT_TIMEOUT);
    // Keystack itself is refused.
    assert(switchblade_mac_proc_signal_checked(GetCurrentProcessId(), 0, 1) == PF_STOP_REFUSED);
    // Force Quit with the confirmed identity ends it.
    assert(switchblade_mac_proc_signal_checked(pid, start, 1) == PF_STOP_SENT);
    assert(WaitForSingleObject(pi.hProcess, 5000) == WAIT_OBJECT_0);
    CloseHandle(pi.hProcess); CloseHandle(pi.hThread); CloseHandle(rd);
    printf("OK\n");
    return 0;
}
