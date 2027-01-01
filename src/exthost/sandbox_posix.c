// Enter confinement before accepting any source. No trusted descriptors beyond stdio.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <unistd.h>
#ifdef __APPLE__
#include <sandbox.h>
#include <libproc.h>
#include <netinet/in.h>
#include <mach/mach.h>
#include <pthread.h>

// Darwin's address space includes large shared mappings. Match the Windows
// job's 128 MiB charge instead, including allocations outside the script heap.
// This thread lives only as long as this single-use worker. Never run without
// accounting, even if a future sandbox disallows the self task query.
static void check_footprint(void) {
    task_vm_info_data_t vm = {0};
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&vm, &count) != KERN_SUCCESS ||
        count < TASK_VM_INFO_REV1_COUNT) _exit(76);
    if (vm.phys_footprint > 128ULL * 1024 * 1024) _exit(77);
}

static void *watch_footprint(void *unused) {
    (void)unused;
    for (;;) {
        check_footprint();
        usleep(5000);
    }
}

static int confine(void) {
    // A custom profile (not the legacy named profiles). No fallback to an
    // unrestricted VM if a future system removes the deprecated entry point.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    return sandbox_init("(version 1)(deny default (with no-log))", 0, NULL);
#pragma clang diagnostic pop
}
#else
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <stddef.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#if defined(__x86_64__)
#define NATIVE_ARCH AUDIT_ARCH_X86_64
#elif defined(__aarch64__)
#define NATIVE_ARCH AUDIT_ARCH_AARCH64
#else
#error Unsupported Linux architecture
#endif
#define ALLOW(name) BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_##name, 0, 1), \
                    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW)
static int confine(void) {
    // Exact syscall numbers also exclude the x32 ABI. No open, sockets,
    // exec, clone, signals to other processes, or descriptor acquisition.
    struct sock_filter code[] = {
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, arch)),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, NATIVE_ARCH, 1, 0),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr)),
        ALLOW(read), ALLOW(write), ALLOW(writev), ALLOW(close), ALLOW(fstat),
        ALLOW(brk), ALLOW(mmap), ALLOW(mremap), ALLOW(munmap), ALLOW(madvise),
        ALLOW(mprotect), ALLOW(clock_gettime), ALLOW(futex), ALLOW(getpid),
        ALLOW(rt_sigreturn), ALLOW(rt_sigprocmask), ALLOW(exit), ALLOW(exit_group),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM),
    };
    struct sock_fprog program = {sizeof code / sizeof code[0], code};
    struct rlimit memory = {512 << 20, 512 << 20};
    return setrlimit(RLIMIT_AS, &memory) || prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) ||
           prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &program);
}
#endif

uint32_t js_sandbox(void) {
#ifndef JS_CPU_SECONDS
#define JS_CPU_SECONDS 2
#endif
    struct rlimit core = {0, 0}, cpu = {JS_CPU_SECONDS, JS_CPU_SECONDS};
    if (setrlimit(RLIMIT_CORE, &core) || setrlimit(RLIMIT_CPU, &cpu)) return 0;
#ifdef __APPLE__
    struct proc_fdinfo fds[256];
    int bytes = proc_pidinfo(getpid(), PROC_PIDLISTFDS, 0, fds, sizeof fds);
    if (bytes <= 0 || bytes >= (int)sizeof fds) return 0;
    for (size_t i = 0; i < (size_t)bytes / sizeof fds[0]; i++)
        if (fds[i].proc_fd > 2 && close(fds[i].proc_fd)) return 0;
#else
    if (syscall(SYS_close_range, 3u, ~0u, 0u)) return 0;
#endif
    if (confine()) return 0;
#ifdef __APPLE__
    check_footprint();
    pthread_t watcher;
    if (pthread_create(&watcher, NULL, watch_footprint, NULL) || pthread_detach(watcher)) return 0;
#endif
#ifdef JS_PROBE
    // Test the native boundary itself, not the absence of JS globals.
    if (open("/etc/passwd", O_RDONLY) != -1 || errno != EPERM) return 0;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
#ifdef __APPLE__
    if (fd >= 0) {
        struct sockaddr_in dest = {.sin_family = AF_INET, .sin_port = htons(1),
                                   .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
        if (connect(fd, (struct sockaddr *)&dest, sizeof dest) != -1 || errno != EPERM) return 0;
        close(fd);
    } else if (errno != EPERM) return 0;
#else
    if (fd != -1 || errno != EPERM) return 0;
#endif
    pid_t child = fork();
    if (child == 0) _exit(1);
    if (child != -1 || errno != EPERM) return 0;
    fprintf(stderr, "PASS: OS denied file, socket, fork\n");
#endif
    return 1;
}
