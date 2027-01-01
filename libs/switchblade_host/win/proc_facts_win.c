// Windows process facts for the shared process model (text form: ../proc_facts_wire.h) and the
// checked stop. Owner from the process token (uid field: the SID's last sub-authority; the stop
// itself compares whole SIDs), start time from GetProcessTimes, executable from
// QueryFullProcessImageNameW, every TCP/UDP listener and established TCP connection from
// GetExtendedTcpTable/GetExtendedUdpTable for IPv4 and IPv6, CPU from two samples, working set.
// The working folder stays unknown: Windows has no supported call for another process's.
// Stop: WM_CLOSE to its top-level windows only. A console break event is not sent: Windows can
// deliver it to every process on that console, so a process without windows is refused.
// Force (the launcher's explicit Force Quit) may TerminateProcess, after the same checks.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <psapi.h>
#include <tlhelp32.h>
#include <stdlib.h>
#include <wchar.h>
#include "../proc_facts_wire.h"

#define PFW_CPU_CAP 8192
typedef struct { DWORD pid; long long start_us; unsigned long long cpu100ns; } PfwPrev;
// Root can collect on a worker during a Ports refresh. Keep OS reads outside the lock.
static SRWLOCK pfw_history = SRWLOCK_INIT;
static PfwPrev *pfw_prev; static size_t pfw_nprev; static unsigned long long pfw_prev_t;

static long long pfw_ft_us(FILETIME ft) {
    unsigned long long v = ((unsigned long long)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
    return (long long)(v / 10ULL) - 11644473600000000LL;  // 1601 -> 1970
}

static unsigned long long pfw_ft_raw(FILETIME ft) { return ((unsigned long long)ft.dwHighDateTime << 32) | ft.dwLowDateTime; }

// The token user SID of `h` copied into `sid` (cap bytes); false when unreadable.
static bool pfw_sid(HANDLE h, BYTE *sid, DWORD cap) {
    HANDLE tok;
    if (!OpenProcessToken(h, TOKEN_QUERY, &tok)) return false;
    BYTE buf[256]; DWORD n = 0;
    bool ok = GetTokenInformation(tok, TokenUser, buf, sizeof buf, &n) != FALSE;
    CloseHandle(tok);
    if (!ok) return false;
    PSID s = ((TOKEN_USER *)buf)->User.Sid;
    return CopySid(cap, sid, s) != FALSE;
}

static long long pfw_rid(PSID s) {
    UCHAR n = *GetSidSubAuthorityCount(s);
    return n ? (long long)*GetSidSubAuthority(s, n - 1u) : -1;
}

static bool pfw_is_system_sid(PSID s) {
    return IsWellKnownSid(s, WinLocalSystemSid) || IsWellKnownSid(s, WinLocalServiceSid) || IsWellKnownSid(s, WinNetworkServiceSid);
}

static const wchar_t *const PFW_PROTECTED[] = {
    L"explorer.exe", L"csrss.exe", L"winlogon.exe", L"dwm.exe", L"lsass.exe", L"services.exe", L"smss.exe",
    L"wininit.exe", L"svchost.exe", L"sihost.exe", L"ctfmon.exe", L"fontdrvhost.exe", L"system", L"registry",
};

static bool pfw_protected(const wchar_t *img) {
    const wchar_t *base = wcsrchr(img, L'\\');
    base = base ? base + 1 : img;
    for (size_t i = 0; i < sizeof PFW_PROTECTED / sizeof PFW_PROTECTED[0]; i++)
        if (_wcsicmp(base, PFW_PROTECTED[i]) == 0) return true;
    return false;
}

static void pfw_utf8(const wchar_t *w, char *out, int cap) {
    if (WideCharToMultiByte(CP_UTF8, 0, w, -1, out, cap, NULL, NULL) <= 0) out[0] = 0;
}

static void *pfw_table(bool tcp, ULONG af) {
    DWORD size = 0; void *t = NULL;
    for (int tries = 0; tries < 4; tries++) {
        DWORD rc = tcp ? GetExtendedTcpTable(t, &size, FALSE, af, TCP_TABLE_OWNER_PID_ALL, 0)
                       : GetExtendedUdpTable(t, &size, FALSE, af, UDP_TABLE_OWNER_PID, 0);
        if (rc == NO_ERROR && t) return t;
        if (rc != ERROR_INSUFFICIENT_BUFFER) { free(t); return NULL; }
        free(t); t = malloc(size); if (!t) return NULL;
    }
    free(t);
    return NULL;
}

static void pfw_net_for(PfFacts *f, DWORD pid, void *t4, void *t6, void *u4, void *u6) {
    char a[64];
    MIB_TCPTABLE_OWNER_PID *x4 = t4;
    for (DWORD i = 0; i < x4->dwNumEntries; i++) {
        MIB_TCPROW_OWNER_PID *r = &x4->table[i];
        if (r->dwOwningPid != pid) continue;
        if (r->dwState == MIB_TCP_STATE_ESTAB) f->conns++;
        else if (r->dwState == MIB_TCP_STATE_LISTEN) {
            struct in_addr ia; ia.s_addr = r->dwLocalAddr; inet_ntop(AF_INET, &ia, a, sizeof a);
            pf_facts_listener(f, '4', a, ntohs((u_short)r->dwLocalPort));
        }
    }
    MIB_TCP6TABLE_OWNER_PID *x6 = t6;
    for (DWORD i = 0; i < x6->dwNumEntries; i++) {
        MIB_TCP6ROW_OWNER_PID *r = &x6->table[i];
        if (r->dwOwningPid != pid) continue;
        if (r->dwState == MIB_TCP_STATE_ESTAB) f->conns++;
        else if (r->dwState == MIB_TCP_STATE_LISTEN) {
            inet_ntop(AF_INET6, r->ucLocalAddr, a, sizeof a);
            pf_facts_listener(f, '6', a, ntohs((u_short)r->dwLocalPort));
        }
    }
    MIB_UDPTABLE_OWNER_PID *y4 = u4;
    for (DWORD i = 0; i < y4->dwNumEntries; i++) {
        MIB_UDPROW_OWNER_PID *r = &y4->table[i];
        if (r->dwOwningPid != pid) continue;
        struct in_addr ia; ia.s_addr = r->dwLocalAddr; inet_ntop(AF_INET, &ia, a, sizeof a);
        pf_facts_listener(f, 'u', a, ntohs((u_short)r->dwLocalPort));
    }
    MIB_UDP6TABLE_OWNER_PID *y6 = u6;
    for (DWORD i = 0; i < y6->dwNumEntries; i++) {
        MIB_UDP6ROW_OWNER_PID *r = &y6->table[i];
        if (r->dwOwningPid != pid) continue;
        inet_ntop(AF_INET6, r->ucLocalAddr, a, sizeof a);
        pf_facts_listener(f, 'v', a, ntohs((u_short)r->dwLocalPort));
    }
}

static DWORD pfw_self_rid(void) {
    BYTE sid[SECURITY_MAX_SID_SIZE];
    return pfw_sid(GetCurrentProcess(), sid, sizeof sid) ? (DWORD)pfw_rid((PSID)sid) : 0xffffffffu;
}

uint64_t switchblade_mac_proc_facts(uint8_t *buf, uint64_t cap) {
    if (!buf || cap < 64) return 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    void *t4 = pfw_table(true, AF_INET), *t6 = pfw_table(true, AF_INET6);
    void *u4 = pfw_table(false, AF_INET), *u6 = pfw_table(false, AF_INET6);
    bool net_ok = t4 && t6 && u4 && u6;
    PfwPrev *now = malloc(PFW_CPU_CAP * sizeof *now);
    FILETIME nowft; GetSystemTimeAsFileTime(&nowft);
    unsigned long long t = pfw_ft_raw(nowft);
    PfWire w = { buf, cap, 0, now != NULL };
    pf_wire_header(&w, (int)GetCurrentProcessId(), (unsigned)pfw_self_rid());
    size_t nnow = 0;
    PROCESSENTRY32W pe; pe.dwSize = sizeof pe;
    BOOL more = Process32FirstW(snap, &pe);
    if (!more) w.ok = false;
    for (; more && w.ok; more = Process32NextW(snap, &pe)) {
        if (pe.th32ProcessID == 0) continue;
        PfFacts f; pf_facts_init(&f);
        char name[MAX_PATH * 3], exe[MAX_PATH * 3], owner[512];
        f.pid = pe.th32ProcessID; f.ppid = pe.th32ParentProcessID;
        pfw_utf8(pe.szExeFile, name, sizeof name); f.name = name;
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
        if (h) {
            FILETIME c, e, k, u;
            if (GetProcessTimes(h, &c, &e, &k, &u)) {
                f.start_us = pfw_ft_us(c);
                unsigned long long cpu = pfw_ft_raw(k) + pfw_ft_raw(u);
                AcquireSRWLockExclusive(&pfw_history);
                unsigned long long dt = pfw_prev && t > pfw_prev_t ? t - pfw_prev_t : 0;
                if (dt > 0)
                    for (size_t i = 0; i < pfw_nprev; i++)
                        if (pfw_prev[i].pid == pe.th32ProcessID && pfw_prev[i].start_us == f.start_us && cpu >= pfw_prev[i].cpu100ns) {
                            f.cpu_x10 = (long long)((double)(cpu - pfw_prev[i].cpu100ns) / (double)dt * 1000.0 + 0.5);
                            break;
                        }
                ReleaseSRWLockExclusive(&pfw_history);
                if (now && nnow < PFW_CPU_CAP) now[nnow++] = (PfwPrev){ pe.th32ProcessID, f.start_us, cpu };
            }
            wchar_t img[MAX_PATH * 2]; DWORD sz = MAX_PATH * 2;
            if (QueryFullProcessImageNameW(h, 0, img, &sz)) { pfw_utf8(img, exe, sizeof exe); f.exe = exe; }
            PROCESS_MEMORY_COUNTERS pmc;
            if (K32GetProcessMemoryInfo(h, &pmc, sizeof pmc)) f.rss = (long long)pmc.WorkingSetSize;
            BYTE sid[SECURITY_MAX_SID_SIZE];
            if (pfw_sid(h, sid, sizeof sid)) {
                f.uid = pfw_rid((PSID)sid);
                f.system = pfw_is_system_sid((PSID)sid) ? 1 : 0;
                wchar_t nm[256], dom[256]; DWORD nn = 256, dn = 256; SID_NAME_USE use;
                if (LookupAccountSidW(NULL, (PSID)sid, nm, &nn, dom, &dn, &use)) { pfw_utf8(nm, owner, sizeof owner); f.owner = owner; }
            }
            if (f.exe && f.system == 0) {
                wchar_t img2[MAX_PATH * 2]; DWORD sz2 = MAX_PATH * 2;
                if (QueryFullProcessImageNameW(h, 0, img2, &sz2) && pfw_protected(img2)) f.system = 1;
            }
            CloseHandle(h);
        }
        if (net_ok) { f.listeners_known = true; f.conns = 0; pfw_net_for(&f, pe.th32ProcessID, t4, t6, u4, u6); }
        pf_wire_row(&w, &f);
    }
    CloseHandle(snap);
    free(t4); free(t6); free(u4); free(u6);
    AcquireSRWLockExclusive(&pfw_history);
    if (now && t > pfw_prev_t) {
        PfwPrev *old = pfw_prev;
        pfw_prev = now; pfw_nprev = nnow; pfw_prev_t = t;
        now = old;
    }
    ReleaseSRWLockExclusive(&pfw_history);
    free(now);
    return w.ok ? w.len : 0;
}

typedef struct { DWORD pid; int closed; } PfwClose;

static BOOL CALLBACK pfw_close_cb(HWND hw, LPARAM lp) {
    PfwClose *c = (PfwClose *)lp;
    DWORD owner = 0;
    GetWindowThreadProcessId(hw, &owner);
    if (owner == c->pid && IsWindowVisible(hw) && GetWindow(hw, GW_OWNER) == NULL) {
        if (PostMessageW(hw, WM_CLOSE, 0, 0)) c->closed++;
    }
    return TRUE;
}

// Toolhelp reports the original parent's number even after it exits. A newer
// occupant cannot be our parent. Fail closed if the snapshot is incomplete.
static bool pfw_parent_or_unknown(DWORD pid, FILETIME created) {
    FILETIME self, e, k, u;
    if (!GetProcessTimes(GetCurrentProcess(), &self, &e, &k, &u)) return true;
    if (CompareFileTime(&created, &self) > 0) return false;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return true;
    bool refuse = true;
    PROCESSENTRY32W pe; pe.dwSize = sizeof pe;
    for (BOOL more = Process32FirstW(snap, &pe); more; more = Process32NextW(snap, &pe)) {
        if (pe.th32ProcessID == GetCurrentProcessId()) {
            refuse = pe.th32ParentProcessID == pid;
            break;
        }
    }
    CloseHandle(snap);
    return refuse;
}

static uint64_t pf_signal(uint64_t pid, int64_t start_us, uint64_t force, const PfReview *review) {
    if (pid <= 4u || pid > 0xffffffffull || (DWORD)pid == GetCurrentProcessId()) return PF_STOP_REFUSED;
    DWORD access = PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE | (force ? PROCESS_TERMINATE : 0);
    HANDLE h = OpenProcess(access, FALSE, (DWORD)pid);
    if (!h) return GetLastError() == ERROR_INVALID_PARAMETER ? PF_STOP_GONE : PF_STOP_DENIED;
    uint64_t rc = PF_STOP_DENIED;
    FILETIME c, e, k, u; DWORD code = 0;
    BYTE sid[SECURITY_MAX_SID_SIZE], me[SECURITY_MAX_SID_SIZE];
    wchar_t img[MAX_PATH * 2]; DWORD sz = MAX_PATH * 2;
    // The handle pins this process object: the checks below and the action hit the same one.
    if (GetExitCodeProcess(h, &code) && code != STILL_ACTIVE) rc = PF_STOP_GONE;
    else if (!GetProcessTimes(h, &c, &e, &k, &u)) rc = PF_STOP_DENIED;
    else if (pfw_parent_or_unknown((DWORD)pid, c)) rc = PF_STOP_REFUSED;
    else if (pfw_ft_us(c) != start_us) rc = PF_STOP_REUSED;
    else if (!pfw_sid(h, sid, sizeof sid) || !pfw_sid(GetCurrentProcess(), me, sizeof me) || !EqualSid((PSID)sid, (PSID)me)) rc = PF_STOP_NOT_OWNER;
    else if (!QueryFullProcessImageNameW(h, 0, img, &sz) || pfw_protected(img)) rc = PF_STOP_REFUSED;
    else if (force) rc = TerminateProcess(h, 1) ? PF_STOP_SENT : PF_STOP_DENIED;
    else {
        if (review) {
            PfFacts f; pf_facts_init(&f);
            char exe[MAX_PATH * 3];
            pfw_utf8(img, exe, sizeof exe);
            f.uid = pfw_rid((PSID)sid); f.exe = exe;
            void *t4 = pfw_table(true, AF_INET), *t6 = pfw_table(true, AF_INET6);
            void *u4 = pfw_table(false, AF_INET), *u6 = pfw_table(false, AF_INET6);
            if (t4 && t6 && u4 && u6) {
                f.listeners_known = true; f.conns = 0;
                pfw_net_for(&f, (DWORD)pid, t4, t6, u4, u6);
            }
            free(t4); free(t6); free(u4); free(u6);
            rc = pf_check_review(review, &f);
            if (rc) { CloseHandle(h); return rc; }
        }
        PfwClose cl = { (DWORD)pid, 0 };
        EnumWindows(pfw_close_cb, (LPARAM)&cl);
        rc = cl.closed > 0 ? PF_STOP_SENT : PF_STOP_NO_GRACEFUL;
    }
    CloseHandle(h);
    return rc;
}

uint64_t switchblade_mac_proc_signal_checked(uint64_t pid, int64_t start_us, uint64_t force) {
    return pf_signal(pid, start_us, force, NULL);
}

uint64_t switchblade_mac_proc_stop_reviewed(uint64_t pid, int64_t start_us, uint64_t uid, uint64_t conns,
    const uint8_t *exe, uint64_t exe_len, const uint8_t *listeners, uint64_t listeners_len) {
    const PfReview r = { uid, conns, exe, listeners, exe_len, listeners_len };
    return pf_signal(pid, start_us, 0, &r);
}

int64_t switchblade_mac_proc_start_us(uint64_t pid) {
    if (pid == 0 || pid > 0xffffffffull) return -1;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, (DWORD)pid);
    if (!h) return -1;
    FILETIME c, e, k, u;
    int64_t s = GetProcessTimes(h, &c, &e, &k, &u) ? pfw_ft_us(c) : -1;
    CloseHandle(h);
    return s;
}
