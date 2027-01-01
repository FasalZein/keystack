// Windows 11. The first copy is a trusted, one-shot launcher: never read the
// request in it. Pass the three pipes directly to an LPAC copy of this image.
#define _WIN32_WINNT 0x0A00
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <windows.h>
#include <userenv.h>
#include <stdint.h>
#include <stdio.h>
#include <wchar.h>

// Both copies are single-use. Exit closes the job even on setup failure.
static void fail(const char *step, DWORD code) {
    fprintf(stderr, "Sandbox: %s (%lu)\n", step, (unsigned long)code);
    fflush(stderr);
    ExitProcess(1);
}

static int launch(const wchar_t *image) {
    HANDLE job = CreateJobObjectW(NULL, NULL);
    if (!job) fail("CreateJobObject", GetLastError());
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {0};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE |
        JOB_OBJECT_LIMIT_ACTIVE_PROCESS | JOB_OBJECT_LIMIT_PROCESS_MEMORY;
    limits.BasicLimitInformation.ActiveProcessLimit = 1;
    limits.ProcessMemoryLimit = 128 * 1024 * 1024;
    if (!SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof limits))
        fail("SetInformationJobObject", GetLastError());

    SECURITY_CAPABILITIES caps = {0}; // no network or other capability SIDs
    // Never share a writable profile between unrelated script invocations.
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    wchar_t profile[64];
    if (swprintf(profile, 64, L"Keystack.ScriptWorker.%08lx%08lx%08lx", now.dwHighDateTime,
            now.dwLowDateTime, GetCurrentProcessId()) < 0) fail("profile name", ERROR_BUFFER_OVERFLOW);
    HRESULT hr = DeriveAppContainerSidFromAppContainerName(profile, &caps.AppContainerSid);
    if (FAILED(hr)) fail("DeriveAppContainerSid", hr);
    STARTUPINFOEXW start = {0};
    start.StartupInfo.cb = sizeof start;
    start.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    HANDLE pipes[] = { GetStdHandle(STD_INPUT_HANDLE), GetStdHandle(STD_OUTPUT_HANDLE), GetStdHandle(STD_ERROR_HANDLE) };
    for (int i = 0; i < 3; i++) {
        DWORD type = GetFileType(pipes[i]);
        if (type != FILE_TYPE_PIPE) fail("stdio pipe", type == FILE_TYPE_UNKNOWN ? GetLastError() : ERROR_INVALID_HANDLE);
        if (!SetHandleInformation(pipes[i], HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT))
            fail("SetHandleInformation", GetLastError());
    }
    start.StartupInfo.hStdInput = pipes[0];
    start.StartupInfo.hStdOutput = pipes[1];
    start.StartupInfo.hStdError = pipes[2];
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(NULL, 5, 0, &size);
    if (!size) fail("attribute size", GetLastError());
    start.lpAttributeList = HeapAlloc(GetProcessHeap(), 0, size);
    if (!start.lpAttributeList) fail("attribute allocation", ERROR_OUTOFMEMORY);
    if (!InitializeProcThreadAttributeList(start.lpAttributeList, 5, 0, &size))
        fail("InitializeProcThreadAttributeList", GetLastError());
    DWORD children = PROCESS_CREATION_CHILD_PROCESS_RESTRICTED;
    DWORD packages = PROCESS_CREATION_ALL_APPLICATION_PACKAGES_OPT_OUT;
#define ATTRIBUTE(key, obj) \
    if (!UpdateProcThreadAttribute(start.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_##key, \
            &(obj), sizeof(obj), NULL, NULL)) fail(#key, GetLastError())
    ATTRIBUTE(SECURITY_CAPABILITIES, caps);
    ATTRIBUTE(HANDLE_LIST, pipes);
    ATTRIBUTE(CHILD_PROCESS_POLICY, children);
    ATTRIBUTE(JOB_LIST, job);
    ATTRIBUTE(ALL_APPLICATION_PACKAGES_POLICY, packages);
#undef ATTRIBUTE
    PROCESS_INFORMATION pi = {0};
    // Windows uses LOCALAPPDATA to construct the AppContainer environment.
    // There is no script storage: point it at a non-writable system location.
    wchar_t root[MAX_PATH];
    UINT count = GetSystemWindowsDirectoryW(root, MAX_PATH);
    if (!count || count >= MAX_PATH) fail("GetSystemWindowsDirectory", count ? ERROR_BUFFER_OVERFLOW : GetLastError());
    wchar_t env[2 * MAX_PATH + 64] = {0};
    if (swprintf(env, _countof(env), L"LOCALAPPDATA=%ls%lcSystemRoot=%ls", root, 0, root) < 0)
        fail("environment", ERROR_BUFFER_OVERFLOW);
#ifdef JS_PROBE
    // A broken Winsock installation must never look like LPAC enforcement.
    WSADATA wsa;
    int startup = WSAStartup(MAKEWORD(2, 2), &wsa);
    if (startup) fail("host WSAStartup", startup);
    WSACleanup();
#endif
    PSID created;
    hr = CreateAppContainerProfile(profile, L"Keystack script", L"One invocation", NULL, 0, &created);
    if (FAILED(hr)) fail("CreateAppContainerProfile", hr);
    FreeSid(created);
    BOOL ok = CreateProcessW(image, NULL, NULL, NULL, TRUE,
        CREATE_SUSPENDED | DETACHED_PROCESS | CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT,
        env, root, &start.StartupInfo, &pi);
    DWORD error = GetLastError();
    // Remove the bootstrap profile before running even the first instruction.
    hr = DeleteAppContainerProfile(profile);
    if (!ok) fail("CreateProcess", error);
    if (FAILED(hr)) fail("DeleteAppContainerProfile", hr);
    if (ResumeThread(pi.hThread) == (DWORD)-1) fail("ResumeThread", GetLastError());
    DeleteProcThreadAttributeList(start.lpAttributeList);
    HeapFree(GetProcessHeap(), 0, start.lpAttributeList);
    FreeSid(caps.AppContainerSid);
    CloseHandle(pi.hThread);
    DWORD status = 1;
    DWORD wait = WaitForSingleObject(pi.hProcess, 10000);
    if (wait != WAIT_OBJECT_0) fail("worker wait", wait == WAIT_FAILED ? GetLastError() : wait);
    if (!GetExitCodeProcess(pi.hProcess, &status)) fail("GetExitCodeProcess", GetLastError());
    if (status > 1) fail("worker exit", status);
    CloseHandle(job); // timeout or launcher death kills all members
    CloseHandle(pi.hProcess);
    return status == 0 ? 0 : 1;
}

#ifdef JS_PROBE
static void probe_network(void) {
    WSADATA wsa;
    int error = WSAStartup(MAKEWORD(2, 2), &wsa);
    if (error == WSASYSCALLFAILURE) {
        // Zero-capability LPAC can block Winsock before socket creation. Only
        // count this if the actual protocol catalog is access-denied too.
        HKEY catalog;
        LSTATUS rc = RegOpenKeyExW(HKEY_LOCAL_MACHINE,
            L"SYSTEM\\CurrentControlSet\\Services\\WinSock2\\Parameters\\Protocol_Catalog9", 0, KEY_QUERY_VALUE, &catalog);
        if (rc != ERROR_ACCESS_DENIED) fail("Winsock catalog", rc);
        fprintf(stderr, "PASS: LPAC denied Winsock catalog (WSAStartup 10107)\n");
        return;
    }
    if (error) fail("WSAStartup", error);
    SOCKET sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (sock != INVALID_SOCKET) {
        struct sockaddr_in addr = {0};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(1);
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (connect(sock, (struct sockaddr *)&addr, sizeof addr) == 0) fail("network allowed", 0);
        if (WSAGetLastError() != WSAEACCES) fail("connect", WSAGetLastError());
        closesocket(sock);
    } else if (WSAGetLastError() != WSAEACCES) fail("socket", WSAGetLastError());
    WSACleanup();
}

static void probe(wchar_t *image) {
    // The workflow creates a real, private canary beside the executable.
    wchar_t path[32768];
    if (swprintf(path, 32768, L"%ls.canary", image) < 0) fail("canary path", ERROR_BUFFER_OVERFLOW);
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f != INVALID_HANDLE_VALUE) fail("canary readable", 0);
    if (GetLastError() != ERROR_ACCESS_DENIED) fail("canary open", GetLastError());
    probe_network();
    STARTUPINFOW si = {0};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi;
    if (CreateProcessW(image, NULL, NULL, NULL, FALSE, CREATE_SUSPENDED, NULL, NULL, &si, &pi)) {
        TerminateProcess(pi.hProcess, 1);
        fail("child allowed", 0);
    }
    if (VirtualAlloc(NULL, 256 * 1024 * 1024, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE)) fail("excess commit allowed", 0);
    fprintf(stderr, "PASS: AppContainer denied private file, network, child and excess commit\n");
}
#endif

uint32_t js_sandbox(void) {
    wchar_t path[32768];
    DWORD len = GetModuleFileNameW(NULL, path, 32768);
    HANDLE token;
    DWORD isolated = 0, n = 0;
    if (!len || len >= 32768) fail("GetModuleFileName", GetLastError());
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) fail("OpenProcessToken", GetLastError());
    if (!GetTokenInformation(token, TokenIsAppContainer, &isolated, sizeof isolated, &n))
        fail("TokenIsAppContainer", GetLastError());
    if (!isolated) ExitProcess(launch(path));
    TOKEN_GROUPS groups;
    if (!GetTokenInformation(token, TokenCapabilities, &groups, sizeof groups, &n))
        fail("TokenCapabilities", GetLastError());
    if (groups.GroupCount) fail("unexpected capabilities", groups.GroupCount);
    BOOL in_job = FALSE;
    if (!IsProcessInJob(GetCurrentProcess(), NULL, &in_job)) fail("IsProcessInJob", GetLastError());
    if (!in_job) fail("missing job", 0);
#ifdef JS_PROBE
    probe(path);
    // The test harness uses a disposable copy, never a guest-controlled request.
    const wchar_t *name = wcsrchr(path, L'\\');
    if (name && !wcscmp(name + 1, L"crash-worker.exe")) {
        putchar('+');
        fflush(stdout);
        ExitProcess(42);
    }
#endif
    CloseHandle(token);
    return 1;
}
